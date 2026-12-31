#include "game/ui.h"

#include <algorithm>
#include <cstring>
#include <utility>

#include "core/array.h"
#include "core/block_pool.h"
#include "core/io/file_requests.h"
#include "core/io/file_streamer.h"
#include "core/memory.h"
#include "core/string_util.h"
#include "core/system_clock.h"
#include "game/anim_events.h"
#include "game/animation.h"
#include "game/audio.h"
#include "game/camera.h"
#include "game/challenges.h"
#include "game/game_callback3.h"
#include "game/engine.h"
#include "game/entity.h"
#include "game/game_main.h"
#include "game/game_mode.h"
#include "game/hud_indicators.h"
#include "game/ingame_view.h"
#include "game/level_elements.h"
#include "game/level_script.h"
#include "game/live_session.h"
#include "game/loading_screen.h"
#include "game/localization.h"
#include "game/model_instance.h"
#include "game/mp_prompts.h"
#include "game/multiplayer.h"
#include "game/named_assets.h"
#include "game/party_party.h"
#include "game/pause.h"
#include "game/profiles.h"
#include "game/session.h"
#include "game/sound_effects.h"
#include "game/transitions.h"
#include "game/worlds.h"
#include "libraries/xam.h"
#include "libraries/xnet.h"
#include "libraries/xui.h"

void* (*g_frontendCreateContext)(); // 0x82E19A3C
void* dword_82E19A40;
void (*g_frontendOnUpdate)(void* unk, int32_t unk2);       // 0x82E19A44
void (*g_frontendOnDraw)(void* unk);                       // 0x82E19A48
void* g_frontendContext;                                   // 0x82E19AB0
bool (*g_frontendFilterMessage)(void* unk, void* message); // 0x82E19A4C
void (*g_frontendOnWorldInit)(void* unk);                  // 0x82E19A50
void (*g_frontendOnWorldDestroy)(void* unk);               // 0x82E19A54
void* dword_82E19A58;
void (*g_frontendCreateApp)(void* unk, App** app); // 0x82E19A5C
uint32_t g_frontendSounds[kFrontendSoundCount];    // 0x82E19A70
GameWorld* g_uiWorld;                              // 0x82E19AB4
int32_t g_uiPauseHolds;                            // 0x82E19A68
int32_t g_previousUiPauseHolds;                    // 0x82E19A6C
uint32_t g_pauseScene = kNoScene;                  // 0x82D8BED0
int32_t g_pauseMenuClosing;                        // 0x82E1A0B4
uint32_t g_pauseMenuCloseFrame;                    // 0x82E1A0B8
void* g_pauseMenuTarget;                           // 0x82E10258
void* g_frontendMsgBoxBaseClass;                   // 0x82E1079C
void* g_frontendMsgBoxClass;                       // 0x82E107A0
void* g_ingameMsgBoxBaseClass;                     // 0x82E107A4
void* g_ingameMsgBoxClass;                         // 0x82E107A8
void* g_frontendButtonMenuBaseClass;               // 0x82E1066C
void* g_frontendButtonMenuClass;                   // 0x82E10670
void* g_ingameButtonMenuBaseClass;                 // 0x82E10674
void* g_ingameButtonMenuClass;                     // 0x82E10678

namespace
{
constexpr int32_t kMessageBoxScene = 102;
constexpr int32_t kButtonBarScene = 103;
constexpr int32_t kButtonLabelLength = 2048;
constexpr int32_t kNoMessageBox = -1;
constexpr int32_t kPauseScene = 24;
constexpr int32_t kPauseSound = 3;           // the g_frontendSounds entry PauseMenu_Open plays
constexpr int32_t kPauseOpenedMessage = 278; // what PauseMenu_Open sends the frontend world
constexpr float kPauseSoundVolume = 0.8f;    // flt_82108A34
constexpr int32_t kPauseMusicCue = 4;        // the frontend table's cue the pause scenes push as music

// 0x824E3AD0, shared by many tables.
void DoNothingFrontend(void*)
{
}

// The message box scene ids MessageBox_Register keeps, one per slot.
int32_t* const kMessageBoxIds[] = {&g_firstMessageBoxId, &g_secondMessageBoxId, &g_thirdMessageBoxId};

uint32_t OwnerSlot(const Profile* owner)
{
    return owner ? static_cast<uint32_t>(owner->padIndex) : kSharedSceneSlot;
}

// What ButtonBar_Open hands the button bar scene.
struct ButtonBarParams
{
    int32_t buttons;
    uint8_t isMultiplayer; // 0x04
};

} // namespace

// 0x823AE6C0. When g_uiPauseHolds drops to 0 the frontend world gets state 1; when it rises from 0, state 0.
void UI_Update()
{
    if (g_isUpdatingUi)
        return;
    g_isUpdatingUi = 1;
    ++g_keepAliveBlockCount;
    if (g_frontendOnUpdate)
        g_frontendOnUpdate(g_frontendContext, 0);
    if (g_app)
        App_Update(g_app);

    if (g_uiWorld && g_uiPauseHolds != g_previousUiPauseHolds)
    {
        if (g_uiPauseHolds == 0 && g_previousUiPauseHolds > 0)
            World_PushState(g_uiWorld, 1);
        else if (g_previousUiPauseHolds == 0 && g_uiPauseHolds > 0)
            World_PushState(g_uiWorld, 0);
        g_previousUiPauseHolds = g_uiPauseHolds;
    }

    MessageBoxes_Prune();
    g_isUpdatingUi = 0;
    --g_keepAliveBlockCount;
}

// 0x823AE800. Frees the app's XUI resources and visuals, unregisters what it registered, then uninits it.
void Display_ApplyPendingMode()
{
    App* const app = g_app;
    if (!app)
        return;
    XuiFreeResources(app->canvas, 0xFFFFFFFF);
    XuiFreeVisuals(nullptr);
    XuiResource_UnregisterProtocol(u"assetMan");
    for (const XuiAssetDesc& typeface : g_typefaceAssets)
    {
        char16_t name[260];
        WString_Printf(name, 260, u"%hs", typeface.familyOrPrefix);
        XuiUnregisterTypeface(name);
    }
    XuiVideo_Unregister();
    app->Uninit();
}

// 0x823AE8A0. Raises g_uiPauseHolds; its first raise queues state 3 on each updating world.
void UI_AddPauseHold()
{
    if (++g_uiPauseHolds != 1)
        return;
    for (WorldSlot& slot : g_worldSlots)
    {
        if (slot.world && (g_activeWorldSlot == &slot || slot.runsInBackground))
            World_PushState(slot.world, 3);
    }
}

// 0x8255A7D8
MessageBoxScene* GameApp_XuiObjectFromHandle(void* object)
{
    if (!g_frontendMsgBoxClass)
    {
        g_frontendMsgBoxClass = XuiFindClass(u"Frontend_MsgBox_c");
        g_frontendMsgBoxBaseClass = XuiFindClass(u"XuiScene");
    }
    void* instance = nullptr;
    XuiCpp_InstanceFromHandle(object, &instance);
    return static_cast<MessageBoxScene*>(instance);
}

// 0x82555350
FullButtonMenu* Frontend_FullButtonMenu_c_FromHandle(void* object)
{
    if (!g_frontendButtonMenuClass)
    {
        g_frontendButtonMenuClass = XuiFindClass(u"Frontend_FullButtonMenu_c");
        g_frontendButtonMenuBaseClass = XuiFindClass(u"XuiScene");
    }
    void* instance = nullptr;
    XuiCpp_InstanceFromHandle(object, &instance);
    return static_cast<FullButtonMenu*>(instance);
}

// 0x8255A850. Forgets each registered box whose scene is gone or clear, and takes it off the modal list.
void MessageBoxes_Prune()
{
    for (int32_t* id : kMessageBoxIds)
    {
        if (*id == kNoMessageBox)
            continue;

        void* object = App_FindScene(g_app, static_cast<uint32_t>(*id));
        MessageBoxScene* box = object ? GameApp_XuiObjectFromHandle(object) : nullptr;
        if (box && box->isInitialised)
            continue;

        SceneStacks* stacks = g_app->sceneStacks;
        for (int32_t i = static_cast<int32_t>(stacks->modalCount) - 1; i >= 0; --i)
        {
            if (stacks->modals[i].sceneId != static_cast<uint32_t>(*id))
                continue;
            for (uint32_t j = i; j + 1 < stacks->modalCount; ++j)
                stacks->modals[j] = stacks->modals[j + 1];
            --stacks->modalCount;
            break;
        }
        *id = kNoMessageBox;
    }
}

// 0x8255B368. Keeps the box's id and puts it on the modal list, blocking the owner's slot or every slot.
void MessageBox_Register(uint32_t sceneId, Profile* owner)
{
    for (int32_t* id : kMessageBoxIds)
    {
        if (*id == kNoMessageBox)
        {
            *id = static_cast<int32_t>(sceneId);
            break;
        }
    }

    SceneStacks* stacks = g_app->sceneStacks;
    if (stacks->modalCount >= kSceneStacksModalCount)
        return;
    SceneStacksModal& modal = stacks->modals[stacks->modalCount];
    modal.mask = owner ? 1 << Player_SlotFromController(owner) : -1;
    modal.sceneId = sceneId;
    ++stacks->modalCount;
}

// 0x8255BED0. Plays the table's cue at the index, if it has one.
void* Audio_PlayCueFromTable(const uint32_t* table, int32_t index)
{
    const uint32_t* const cue = &table[index];
    if (!*cue)
        return nullptr;
    return Audio_PlayCueHash(cue, 0, kPauseSoundVolume);
}

// 0x8255BF18. Pushes the table's cue 4 on the world's music stack while there's room; -1 when it doesn't.
int32_t Audio_PushMusicFromTable(const uint32_t* table, GameWorld* world)
{
    if (!world)
        return -1;
    WorldMusic* const block = world->music;
    if (!block || block->musicDepth >= 6)
        return -1;
    const uint32_t* const cue = &table[kPauseMusicCue];
    if (!*cue)
        return -1;
    const int32_t index = WorldMusic_PushMusic(block, cue, kPauseSoundVolume, 1);
    block->tracks[index].playsWhilePaused = 1;
    return index;
}

// 0x8255B428. Opens the pause scene for the player; each local player's IngameView_GetChallengeScoreTimeScene scene is held up.
void PauseMenu_Open(void* target, Profile* player)
{
    if (g_pauseScene != kNoScene)
        return;
    g_pauseMenuClosing = 0;
    Audio_PlayCueFromTable(g_frontendSounds, kPauseSound);
    g_pauseScene = App_OpenScene(g_app, kPauseScene, nullptr, static_cast<uint32_t>(player->padIndex),
                                   reinterpret_cast<uintptr_t>(target), 0, 0, 0, 0);
    for (uint32_t slot = 0; slot < 2; ++slot)
    {
        Profile* const local = Session_GetLocalPlayerInSlot(slot, false);
        if (!local)
            continue;
        if (UIScene* const holder = IngameView_GetChallengeScoreTimeScene(g_app->layoutStack, local))
            ++holder->hideCount;
    }
    g_pauseMenuTarget = target;

    // The Xbox doesn't check the frontend world's level block before reading its script.
    if (g_uiWorld)
    {
        LevelScript* const script = &g_uiWorld->level->script;
        if (script->isRecording && !script->isReplay)
        {
            if (script->skipsNextGrab)
                script->skipsNextGrab = 0;
            else
                script->wantsScreenGrab = 1;
        }
    }
    alignas(16) uint8_t message[0x40];
    WorldMessage_Init(message, kPauseOpenedMessage);
    World_SendToObjects(g_uiWorld, message);
}

// 0x8255B598. Closes the pause scene's child scene if it has one, else the pause scene, then saves for the player.
void PauseMenu_Close(Profile* player, int32_t destroy)
{
    g_pauseMenuClosing = 1;
    if (g_pauseScene != kNoScene)
    {
        UIScene* const found = App_FindSceneInstance(g_app->sceneTable, g_pauseScene);
        if (auto* const scene = static_cast<Pause*>(found))
        {
            if (scene->componentSelectionScene != kNoScene)
            {
                if (UIScene* const child = App_FindSceneInstance(g_app->sceneTable, scene->componentSelectionScene))
                {
                    scene->componentSelectionScene = kNoScene;
                    UIScene_Close(child);
                }
                return;
            }
            App_CloseScene(g_app, &g_pauseScene, destroy);
        }
    }
    if (!destroy)
    {
        for (uint32_t slot = 0; slot < 2; ++slot)
        {
            Profile* const local = Session_GetLocalPlayerInSlot(slot, false);
            if (!local)
                continue;
            UIScene* const holder = IngameView_GetChallengeScoreTimeScene(g_app->layoutStack, local);
            if (holder && holder->hideCount)
                --holder->hideCount;
        }
    }
    if (player && g_savesInFlight.load() <= 0 && g_session.hasFirstPlayer && !g_session.players[0]->isGuest && player->canSave &&
        !g_session.players[0]->isSignedOut)
        Player_SaveGame(player);
    if (g_gameMode == 2 && g_isPadLost)
        Game_SetMode(4);
    g_pauseMenuCloseFrame = g_frameCount;
}

// 0x8255B7E8. The player the pause scene is open for, or null.
Profile* PauseMenu_GetPlayer()
{
    if (g_pauseScene == kNoScene)
        return nullptr;
    const UIScene* const scene = App_FindSceneInstance(g_app->sceneTable, g_pauseScene);
    if (!scene || !g_session.hasFirstPlayer)
        return nullptr;
    return scene->userIndex == kSharedSceneSlot ? g_session.players[0] : Profile_FindLocal(scene->userIndex);
}

// 0x825553C8. Opens the button bar scene for the owner's slot; returns its id.
uint32_t ButtonBar_Open(Profile* owner, int32_t buttons, uint8_t isMultiplayer)
{
    ButtonBarParams params;
    params.buttons = buttons;
    params.isMultiplayer = isMultiplayer;
    return App_OpenScene(g_app, kButtonBarScene, &params, OwnerSlot(owner), 0, 0, 0, 0, 0);
}

// 0x825B5028. Shows the label's button menu text, or hides the button when there is none.
void FullButtonMenu_SetLabel(FullButtonMenu* menu, const char* label, void** element, void** textElement,
                             uint8_t* hidden)
{
    float opacity = menu->emptyOpacity;
    *hidden = 1;
    const char16_t* text = u"";
    char16_t buffer[kButtonLabelLength] = {};
    if (label && *label)
    {
        GameText_GetButtonMenu(label, buffer, kButtonLabelLength, 1);
        if (buffer[0])
        {
            *hidden = 0;
            opacity = 1.0f;
        }
        text = buffer;
    }
    XuiTextElement_SetText(*textElement, text);
    XuiElementSetOpacity(*element, opacity);
}

namespace
{
// Labels one of the button bar scene's buttons, in both of its text elements.
void SetButtonBarLabel(uint32_t sceneId, const char* label, int element, int text, int text2)
{
    FullButtonMenu* const menu = Frontend_FullButtonMenu_c_FromHandle(App_FindScene(g_app, sceneId));
    if (!menu)
        return;
    FullButtonMenu_SetLabel(menu, label, &menu->buttons[element], &menu->labels[text], &menu->labelHidden[element]);
    FullButtonMenu_SetLabel(menu, label, &menu->buttons[element], &menu->labels[text2], &menu->labelHidden[element]);
}
} // namespace

// 0x82555430
void ButtonBar_SetShown(uint32_t sceneId, int32_t show)
{
    void* const object = App_FindScene(g_app, sceneId);
    if (!object)
        return;
    if (FullButtonMenu* const menu = Frontend_FullButtonMenu_c_FromHandle(object))
        XuiElementSetShow(menu->object, show);
}

// 0x82555490
void ButtonBar_SetALabel(uint32_t sceneId, const char* label)
{
    SetButtonBarLabel(sceneId, label, 0, 8, 12);
}

// 0x82555500
void ButtonBar_SetBLabel(uint32_t sceneId, const char* label)
{
    SetButtonBarLabel(sceneId, label, 1, 7, 11);
}

// 0x82555570
void ButtonBar_SetXLabel(uint32_t sceneId, const char* label)
{
    SetButtonBarLabel(sceneId, label, 2, 6, 10);
}

// 0x825555E0
void ButtonBar_SetYLabel(uint32_t sceneId, const char* label)
{
    SetButtonBarLabel(sceneId, label, 3, 5, 9);
}

// 0x82555650. Labels the button bar scene's buttons; several buttons show the same label twice.
void ButtonBar_SetAllLabels(uint32_t sceneId, const char* a, const char* b, const char* x, const char* y,
                          const char* rightBumper, const char* start, const char* back)
{
    void* object = App_FindScene(g_app, sceneId);
    FullButtonMenu* menu = Frontend_FullButtonMenu_c_FromHandle(object);
    if (!menu)
        return;

    auto set = [menu](const char* label, int element, int text) {
        FullButtonMenu_SetLabel(menu, label, &menu->buttons[element], &menu->labels[text], &menu->labelHidden[element]);
    };
    set(a, 0, 8);
    set(a, 0, 12);
    set(b, 1, 7);
    set(b, 1, 11);
    set(x, 2, 6);
    set(x, 2, 10);
    set(y, 3, 5);
    set(y, 3, 9);
    set("", 5, 3);
    set("", 4, 4);
    set(rightBumper, 7, 1);
    set("", 6, 2);
    FullButtonMenu_SetLabel(menu, "", &menu->buttons[8], &menu->labels[0], &menu->labelHidden[10]);
    FullButtonMenu_SetLabel(menu, start, &menu->buttons[10], &menu->labels[15], &menu->labelHidden[9]);
    FullButtonMenu_SetLabel(menu, back, &menu->buttons[9], &menu->labels[14], &menu->labelHidden[8]);
    FullButtonMenu_SetLabel(menu, back, &menu->buttons[9], &menu->labels[13], &menu->labelHidden[8]);
}

// 0x82568268
ButtonBarLabels::ButtonBarLabels() = default;

// 0x82568CC0
ButtonBarLabels::~ButtonBarLabels() = default;

// 0x82568308
void ButtonBarLabels_Clear(ButtonBarLabels* labels)
{
    for (std::string* label : {&labels->a, &labels->b, &labels->x, &labels->y, &labels->rightBumper,
                               &labels->back, &labels->start})
        label->clear();
    labels->aText.clear();
}

// 0x8254AFD0. Sets the element's "TextColor" property.
void XuiElement_SetTextColor(void* const* element, uint32_t colour)
{
    XUIElementPropVal value;
    XUIElementPropVal_Init(&value);
    uint32_t id = 0;
    XuiObjectGetPropertyId(*element, u"TextColor", &id);
    XUIElementPropVal_SetColorARGB(&value, colour & 0xFF, colour >> 24, (colour >> 16) & 0xFF, (colour >> 8) & 0xFF);
    XuiObjectSetProperty(*element, id, 0, &value);
    XUIElementPropVal_Clear(&value);
}

namespace
{
// A volume slider kind's text key, icon asset and the icon's XUI path.
struct VolumeSliderRow
{
    const char* text;
    const char* icon;
    const char16_t* path;
};

// 0x82D8BF20
const VolumeSliderRow kVolumeSliderRows[5] = {
    {"pause_musicvolume", "musicvolumeicon", u"tex://musicVolumeIcon"},
    {"pause_sfxvolume", "sfxvolumeicon", u"tex://sfxVolumeIcon"},
    {"pause_speechvolume", "speechvolumeicon", u"tex://speechVolumeIcon"},
    {"pause_displaybrightness", "displaybrightnessicon", u"tex://displayBrightnessIcon"},
    {"pause_displaycontrast", "displaycontrasticon", u"tex://displayContrastIcon"},
};

// A kind's icon, 16 bytes on the Xbox, shared by the sliders that show it.
struct VolumeSliderIcon
{
    int32_t wasLookedUp; // 0x00, set once it was looked for
    void* asset;         // 0x04, the icon's asset
    void* texture;       // 0x08, its XUI texture
    int32_t userCount;   // 0x0C, its users
};

// 0x82CF1798, its static initializer
VolumeSliderIcon s_volumeSliderIcons[5]; // 0x82E28D98
}                                        // namespace

// 0x8254B208
void XuiMessage_InitSetImage(XuiMessage* message, XuiSetImageData* data, const char16_t* path)
{
    constexpr uint32_t kMessageSetImage = 2018;
    XuiMessage_Init(message, kMessageSetImage);
    XuiObject_XuiMessageSetData(message, data, sizeof(*data));
    data->path = path;
    data->itemIndex = 0;
    data->association = 0;
    data->isItem = 0;
    data->unk14 = 0;
    data->unk18 = 0;
}

// 0x8254B270
void VolumeSlider_SetTextAndIcon(void* const* slider, int32_t kind)
{
    constexpr int32_t kTextSize = 256;
    VolumeSliderIcon& icon = s_volumeSliderIcons[kind];
    const VolumeSliderRow& row = kVolumeSliderRows[kind];
    if (!icon.wasLookedUp)
    {
        AssetId id = 0;
        if (NamedAssets_Find(row.icon, &id))
        {
            icon.asset = Asset_Get(&id, 0);
            XuiTextureCache_AddTextureRecord(static_cast<const TextureRecord*>(icon.asset), row.path, &icon.texture, 0);
        }
        icon.wasLookedUp = 1;
    }
    ++icon.userCount;
    char16_t text[kTextSize];
    GameText_GetFrontEnd(row.text, text, kTextSize, 1);
    XuiMessage message{};
    XuiSetTextData textData{};
    XuiMessage_InitSetText(&message, &textData, text);
    XuiSendMessage(*slider, &message);
    XuiSetImageData imageData{};
    XuiMessage_InitSetImage(&message, &imageData, row.path);
    XuiSendMessage(*slider, &message);
}

// 0x8254B348
void VolumeSlider_ReleaseIcon(int32_t kind)
{
    VolumeSliderIcon& icon = s_volumeSliderIcons[kind];
    if (icon.userCount <= 0)
        return;
    if (--icon.userCount)
        return;
    Asset_Release(icon.asset);
    icon.asset = nullptr;
    icon.wasLookedUp = 0;
    XuiTextureCache_Release(icon.texture, 1);
    icon.texture = nullptr;
}

// 0x825CA040. Sets the box's callbacks; a replaced notify callback is told first, with a null owner.
void MessageBox_SetButtonCallbacks(MessageBoxScene* box, MessageBoxCallback onFirst, void* firstData,
                              MessageBoxCallback onSecond, void* secondData, MessageBoxCallback onThird,
                              void* thirdData, MessageBoxNotify notify, void* notifyData)
{
    box->showsButtons = 1;
    XuiSend_XM_CONTROL_SET_ENABLE(box->okButton, 1);
    XuiSend_XM_CONTROL_SET_ENABLE(box->cancelButton, box->showsButtons || box->enablesCancel);
    XuiElementSetShow(box->okButton, box->showsButtons);
    XuiElementSetShow(box->cancelButton, box->showsButtons);
    if (box->notify)
    {
        box->notify(box->notifyData, nullptr);
        box->notify = nullptr;
    }
    box->onFirst = onFirst;
    box->firstData = firstData;
    box->onSecond = onSecond;
    box->secondData = secondData;
    box->onThird = onThird;
    box->thirdData = thirdData;
    box->notify = notify;
    box->notifyData = notifyData;
    box->textSource = 0;
    box->textSourceData = 0;
    MessageBox_HideDuringTransition(box);
}

// 0x825C9F70. Sets the box's one button; a replaced notify callback is told first, with a null owner.
void MessageBox_SetOneButtonCallback(MessageBoxScene* box, MessageBoxCallback onFirst, void* firstData, int32_t enablesCancel,
                            MessageBoxNotify notify, void* notifyData)
{
    box->showsButtons = 0;
    if (box->notify)
    {
        box->notify(box->notifyData, nullptr);
        box->notify = nullptr;
    }
    box->enablesCancel = enablesCancel;
    XuiSend_XM_CONTROL_SET_ENABLE(box->okButton, 1);
    XuiSend_XM_CONTROL_SET_ENABLE(box->cancelButton, box->showsButtons || box->enablesCancel);
    XuiElementSetShow(box->okButton, box->showsButtons);
    XuiElementSetShow(box->cancelButton, box->showsButtons);
    box->onFirst = onFirst;
    box->firstData = firstData;
    box->onSecond = nullptr;
    box->secondData = nullptr;
    box->notify = notify;
    box->notifyData = notifyData;
    box->textSource = 0;
    box->textSourceData = 0;
    MessageBox_HideDuringTransition(box);
}

// 0x825CA518. While g_transitionModel or the frontend world's three fields are set, the box and its button bar are
// hidden through hideCount, and the box takes note of the focus; after, it shows them again.
void MessageBox_HideDuringTransition(MessageBoxScene* box)
{
    const GameWorld* frontend = g_uiWorld;
    const bool worldReady = frontend && frontend->movie.movie && frontend->movie.isShowingIntro && frontend->movie.raisesButtonBar;
    const bool hides = g_transitionModel || worldReady;
    if (box->isHiddenByTransition)
    {
        if (hides)
            return;
        --box->hideCount;
        if (box->hidButtonBar == 1)
        {
            if (box->buttonBarScene != kNoScene)
            {
                if (void* object = App_FindScene(g_app, box->buttonBarScene))
                    --UIScene_FromObject(object)->hideCount;
            }
            box->hidButtonBar = 0;
        }
        box->isHiddenByTransition = 0;
        if (box->hadFocus == 1)
            XuiElementGetUserFocus(box->focusUser);
        return;
    }
    if (!hides)
        return;

    ++box->hideCount;
    if (box->buttonBarScene != kNoScene)
    {
        if (void* object = App_FindScene(g_app, box->buttonBarScene))
        {
            UIScene* bar = UIScene_FromObject(object);
            if (!bar->hideCount)
            {
                bar->hideCount = 1;
                box->hidButtonBar = 1;
            }
        }
    }
    box->isHiddenByTransition = 1;
    if (XuiElementHasFocus(box->object))
    {
        box->hadFocus = 1;
        box->focusUser = XuiElementGetFocusUser(box->object);
        UIScene_RegisterFocus(box);
    }
}

namespace
{
constexpr int32_t kIngameMessageBoxScene = 6;
constexpr int32_t kCloseCue = 0; // the g_frontendSounds entry a button press plays

Profile* BoxOwner(const MessageBoxScene* box)
{
    return box->userIndex == kSharedSceneSlot ? g_session.players[0] : Profile_FindLocal(box->userIndex);
}

// Whether the scene is on top of a stack the last message box on the modal list blocks, or any stack without one.
bool OnTopOfAStack(uint32_t sceneId)
{
    const SceneStacks* const stacks = g_app->sceneStacks;
    const int32_t modals = static_cast<int32_t>(stacks->modalCount);
    const int32_t mask = modals <= 0 ? -1 : stacks->modals[modals - 1].mask;
    for (int32_t i = 0; i < kSceneStackCount; ++i)
    {
        const Array* const stack = stacks->stacks[i];
        if (!(mask & (1 << i)) || stack->end == stack->begin)
            continue;
        uint32_t top = 0;
        std::memcpy(&top, stack->end - stack->elementSize, sizeof(top));
        if (top == sceneId)
            return true;
    }
    return false;
}

int32_t CreateMessageBox(void* object, void** instance, int32_t sceneIndex)
{
    *instance = nullptr;
    auto* const scene = new MessageBoxScene(sceneIndex);
    if (!scene)
        return static_cast<int32_t>(0x8007000Eu);
    scene->object = object;
    *instance = scene;
    return 0;
}
} // namespace

// 0x825C9BB0
MessageBoxScene::MessageBoxScene(int32_t sceneIndex) : UIScene(sceneIndex)
{
}

// 0x825C9CB8. Both buttons start hidden and off; split screen hides the ingame box's background.
int32_t MessageBoxScene::OnInit(const void*)
{
    static constexpr const char16_t* kOtherButtons[12] = {
        u"buttonBack",    u"buttonStart",  u"buttonLeftTrigger", u"buttonRightTrigger",
        u"buttonDPadLeft", u"buttonDPadRight", u"buttonDPadUp",  u"buttonDPadDown",
        u"buttonLS",      u"buttonRS",     u"buttonLB",          u"buttonRB"};
    XuiElementGetChildById(object, u"buttonOK", &okButton);
    XuiElementGetChildById(object, u"buttonCancel", &cancelButton);
    XuiElementGetChildById(object, u"buttonX", &xButton);
    XuiElementGetChildById(object, u"buttonY", &yButton);
    XuiElementGetChildById(object, u"titleText", &titleText);
    for (int32_t i = 0; i < 12; ++i)
        XuiElementGetChildById(object, kOtherButtons[i], &otherButtons[i]);
    usesSceneStacks = 1;
    XuiElementSetShow(okButton, 0);
    XuiElementSetShow(cancelButton, 0);
    XuiSend_XM_CONTROL_SET_ENABLE(okButton, 0);
    XuiSend_XM_CONTROL_SET_ENABLE(cancelButton, 0);
    enablesCancel = 0;
    void* background = nullptr;
    XuiElementGetChildById(object, u"bg", &background);
    if (CameraSystem_IsSplitScreen() && sceneIndex == kIngameMessageBoxScene)
        XuiElementSetShow(background, 0);
    onFirst = nullptr;
    onSecond = nullptr;
    onThird = nullptr;
    firstData = nullptr;
    secondData = nullptr;
    thirdData = nullptr;
    closesNextTick = 0;
    return 1;
}

// 0x825C9ED8. Tells the notify callback and closes the button bar.
void MessageBoxScene::OnDestroy()
{
    if (notify)
    {
        notify(notifyData, nullptr);
        notify = nullptr;
    }
    if (buttonBarScene != kNoScene)
    {
        App_CloseScene(g_app, &buttonBarScene, 1);
        buttonBarScene = kNoScene;
    }
}

// 0x825C9F58. Unless kept, a box closes when a world goes.
void MessageBoxScene::OnWorldLeft(uintptr_t)
{
    if (!staysOpen)
        UIScene_Close(this);
}

// 0x825CA120. Refills the text, hides under another box on top, and closes when a button asked it to.
void MessageBoxScene::Update(float)
{
    std::u16string text;
    MessageBox_HideDuringTransition(this);
    if (textSource)
    {
        textSource(textSourceData, &text);
        XuiTextElement_SetText(titleText, text.c_str());
    }
    bool covered = false;
    bool onTop = false;
    for (const int32_t* id : kMessageBoxIds)
    {
        if (*id == kNoMessageBox || !OnTopOfAStack(static_cast<uint32_t>(*id)))
            continue;
        void* const object = App_FindScene(g_app, static_cast<uint32_t>(*id));
        if (object && GameApp_XuiObjectFromHandle(object) == this)
        {
            onTop = true;
            break;
        }
        covered = true;
    }
    if (covered && !onTop)
    {
        if (!isCovered)
        {
            isCovered = 1;
            ++hideCount;
        }
    }
    else if (isCovered)
    {
        isCovered = 0;
        --hideCount;
    }
    if (closesNextTick)
    {
        closesNextTick = 0;
        if (notify)
        {
            notify(notifyData, nullptr);
            notify = nullptr;
        }
        if (buttonBarScene != kNoScene)
        {
            App_CloseScene(g_app, &buttonBarScene, 1);
            buttonBarScene = kNoScene;
        }
        UIScene_Close(this);
    }
}

// 0x825CA310. A press runs its button's callback; one that returns true closes the box.
int32_t MessageBoxScene::OnPressing(void* source, int32_t, uint8_t)
{
    Profile* const owner = g_session.hasFirstPlayer ? BoxOwner(this) : nullptr;
    MessageBoxCallback callback = nullptr;
    void* data = nullptr;
    if ((source == okButton && !enablesCancel) || (source == cancelButton && enablesCancel))
    {
        callback = onFirst;
        data = firstData;
    }
    else if (showsButtons && source == cancelButton)
    {
        callback = onSecond;
        data = secondData;
    }
    else if (showsButtons && source == xButton)
    {
        if (!onThird)
            return 1;
        callback = onThird;
        data = thirdData;
    }
    else
    {
        if (source == xButton || source == yButton)
            return 1;
        for (void* const button : otherButtons)
        {
            if (source == button)
                return 1;
        }
        return 0;
    }
    bool close = true;
    if (callback)
    {
        notify = nullptr;
        close = callback(data, owner);
    }
    Audio_PlayCueFromTable(g_frontendSounds, kCloseCue);
    if (close)
    {
        if (sceneIndex == kIngameMessageBoxScene)
            IngameView_HideMsgBox(BoxOwner(this), 0);
        else
            closesNextTick = 1;
    }
    return 1;
}

// 0x825C9A90
int32_t Ingame_MsgBox_c_CreateInstance(void* object, void** instance)
{
    return CreateMessageBox(object, instance, kIngameMessageBoxScene);
}

// 0x825C9B20
int32_t Frontend_MsgBox_c_CreateInstance(void* object, void** instance)
{
    return CreateMessageBox(object, instance, kMessageBoxScene);
}

// 0x825CA688
void Ingame_MsgBox_c_RegisterClasses()
{
    const auto registerScene = [](const char16_t* name, int32_t (*create)(void*, void**), void*& nameClass,
                                  void*& baseClass) {
        XuiClassInfo info{};
        info.name = name;
        info.baseName = u"XuiScene";
        info.objectProc = XuiCpp_ObjectProc;
        info.create = create;
        info.destroy = XuiCppScene_DestroyInstance;
        void* handle = nullptr;
        XuiRegisterClass(&info, &handle);
        nameClass = XuiFindClass(name);
        baseClass = XuiFindClass(u"XuiScene");
    };
    registerScene(u"Ingame_MsgBox_c", Ingame_MsgBox_c_CreateInstance, g_ingameMsgBoxClass, g_ingameMsgBoxBaseClass);
    registerScene(u"Frontend_MsgBox_c", Frontend_MsgBox_c_CreateInstance, g_frontendMsgBoxClass, g_frontendMsgBoxBaseClass);
}

namespace
{
constexpr int32_t kIngameButtonBarScene = 16;
constexpr float kNoTextOpacity = 0.25f;

// 0x8255B248. Whether a message box on top of a stack has a button bar other than this menu.
bool FullButtonMenu_IsCoveredByMessageBox(const FullButtonMenu* menu)
{
    bool covered = false;
    for (const int32_t* id : kMessageBoxIds)
    {
        if (*id == kNoMessageBox || !OnTopOfAStack(static_cast<uint32_t>(*id)))
            continue;
        void* const object = App_FindScene(g_app, static_cast<uint32_t>(*id));
        const MessageBoxScene* const box = object ? GameApp_XuiObjectFromHandle(object) : nullptr;
        if (box && box->buttonBarScene != kNoScene)
        {
            void* const bar = App_FindScene(g_app, box->buttonBarScene);
            if (bar && UIScene_FromObject(bar) == menu)
                return false;
        }
        covered = true;
    }
    return covered;
}

// The frontend button bar's back scene for the buttons it was opened with, or 0 for none.
uint32_t ButtonBarBackScene(const ButtonBarParams& params)
{
    switch (params.buttons)
    {
    case 4: return 1;
    case 8: return 2;
    case 64: return 3;
    case 128: return 4;
    case 2: return params.isMultiplayer ? 10 : 5;
    case 16: return 6;
    case 32: return 7;
    case 256: return 8;
    case 512: return 9;
    case 1024: return 11;
    case 2048: return 12;
    default: return 0;
    }
}

int32_t CreateFullButtonMenu(void* object, void** instance, int32_t sceneIndex)
{
    *instance = nullptr;
    auto* const scene = new FullButtonMenu(sceneIndex);
    if (!scene)
        return static_cast<int32_t>(0x8007000Eu);
    scene->object = object;
    *instance = scene;
    return 0;
}
} // namespace

// 0x825B4C18
FullButtonMenu::FullButtonMenu(int32_t sceneIndex) : UIScene(sceneIndex) {}

// 0x825B4CC8. Finds the buttons and their labels, then sets a frontend bar's back scene.
int32_t FullButtonMenu::OnInit(const void* data)
{
    XuiElementGetChildById(object, u"backLabel", &labels[14]);
    XuiElementGetChildById(object, u"startLabel", &labels[15]);
    XuiElementGetChildById(object, u"dPadLabel", &labels[0]);
    XuiElementGetChildById(object, u"rBumperLabel", &labels[1]);
    XuiElementGetChildById(object, u"lBumperLabel", &labels[2]);
    XuiElementGetChildById(object, u"rTriggerLabel", &labels[3]);
    XuiElementGetChildById(object, u"lTriggerLabel", &labels[4]);
    XuiElementGetChildById(object, u"yButtonLabel", &labels[5]);
    XuiElementGetChildById(object, u"xButtonLabel", &labels[6]);
    XuiElementGetChildById(object, u"bButtonLabel", &labels[7]);
    XuiElementGetChildById(object, u"aButtonLabel", &labels[8]);
    XuiElementGetChildById(object, u"yButtonLabel_tm", &labels[9]);
    XuiElementGetChildById(object, u"xButtonLabel_tm", &labels[10]);
    XuiElementGetChildById(object, u"bButtonLabel_tm", &labels[11]);
    XuiElementGetChildById(object, u"aButtonLabel_tm", &labels[12]);
    XuiElementGetChildById(object, u"backLabel_tm", &labels[13]);
    XuiElementGetChildById(object, u"aButton", &buttons[0]);
    XuiElementGetChildById(object, u"bButton", &buttons[1]);
    XuiElementGetChildById(object, u"xButton", &buttons[2]);
    XuiElementGetChildById(object, u"yButton", &buttons[3]);
    XuiElementGetChildById(object, u"lTrigger", &buttons[4]);
    XuiElementGetChildById(object, u"rTrigger", &buttons[5]);
    XuiElementGetChildById(object, u"lBumper", &buttons[6]);
    XuiElementGetChildById(object, u"rBumper", &buttons[7]);
    XuiElementGetChildById(object, u"dPad", &buttons[8]);
    XuiElementGetChildById(object, u"start", &buttons[10]);
    XuiElementGetChildById(object, u"back", &buttons[9]);
    emptyOpacity = kNoTextOpacity;
    buttonSet = *static_cast<const int32_t*>(data); // the ingame menus pass the buttons alone
    labelsRefreshed = 0;
    RefreshLabels();
    usesSceneStacks = 0;
    if (sceneIndex == kButtonBarScene)
    {
        if (const uint32_t backScene = ButtonBarBackScene(*static_cast<const ButtonBarParams*>(data)))
        {
            XuiSceneSetBackScene(object, 0, backScene);
            XuiSceneSetBackScene(object, 1, backScene);
        }
    }
    return 1;
}

// 0x825B5020
void FullButtonMenu::Update(float)
{
    RefreshLabels();
}

// 0x825B50E8. Shows the buttons the bar's mode uses, dims those without text and hides under a message box.
void FullButtonMenu::RefreshLabels()
{
    labelsRefreshed = 1;
    const bool a = buttonSet == 0x80;
    const bool b = buttonSet == 0x100;
    const bool x = buttonSet == 0x200;
    const bool back = buttonSet == 0x400;
    if (a || b || x)
    {
        XuiElementSetShow(buttons[0], a);
        XuiElementSetShow(labels[8], a);
        XuiElementSetShow(buttons[1], b);
        XuiElementSetShow(labels[7], b);
        XuiElementSetShow(buttons[2], x);
        XuiElementSetShow(labels[6], x);
        XuiElementSetShow(buttons[9], back);
        XuiElementSetShow(labels[14], back);
    }
    for (int i = 0; i < 8; ++i)
        XuiElementSetOpacity(buttons[i], labelHidden[i] ? emptyOpacity : 1.0f);
    XuiElementSetOpacity(buttons[8], labelHidden[10] ? emptyOpacity : 1.0f);
    XuiElementSetOpacity(buttons[10], labelHidden[9] ? emptyOpacity : 1.0f);
    XuiElementSetOpacity(buttons[9], labelHidden[8] ? emptyOpacity : 1.0f);
    if (FullButtonMenu_IsCoveredByMessageBox(this))
    {
        if (!isCovered)
        {
            isCovered = 1;
            ++hideCount;
        }
    }
    else if (isCovered)
    {
        --hideCount;
        isCovered = 0;
    }
}

// 0x825B4AA0
int32_t Ingame_FullButtonMenu_c_CreateInstance(void* object, void** instance)
{
    return CreateFullButtonMenu(object, instance, kIngameButtonBarScene);
}

// 0x825B4B30
int32_t Frontend_FullButtonMenu_c_CreateInstance(void* object, void** instance)
{
    return CreateFullButtonMenu(object, instance, kButtonBarScene);
}

// 0x825B5368
void Ingame_FullButtonMenu_c_RegisterClasses()
{
    const auto registerScene = [](const char16_t* name, int32_t (*create)(void*, void**), void*& nameClass,
                                  void*& baseClass) {
        XuiClassInfo info{};
        info.name = name;
        info.baseName = u"XuiScene";
        info.objectProc = XuiCpp_ObjectProc;
        info.create = create;
        info.destroy = XuiCppScene_DestroyInstance;
        void* handle = nullptr;
        XuiRegisterClass(&info, &handle);
        nameClass = XuiFindClass(name);
        baseClass = XuiFindClass(u"XuiScene");
    };
    registerScene(u"Ingame_FullButtonMenu_c", Ingame_FullButtonMenu_c_CreateInstance, g_ingameButtonMenuClass,
                  g_ingameButtonMenuBaseClass);
    registerScene(u"Frontend_FullButtonMenu_c", Frontend_FullButtonMenu_c_CreateInstance, g_frontendButtonMenuClass,
                  g_frontendButtonMenuBaseClass);
}

namespace
{
// Shared by the two show calls: opens the box and its button bar, labels them and registers the box.
uint32_t ShowMessageBox(Profile* owner, void* world, const char16_t* text, int32_t buttons, const char* first,
                        const char* second, const char* third, MessageBoxCallback onFirst, void* firstData,
                        MessageBoxCallback onSecond, void* secondData, MessageBoxCallback onThird, void* thirdData,
                        MessageBoxNotify notify, void* notifyData, int32_t flag)
{
    const uint32_t id = App_OpenScene(g_app, kMessageBoxScene, nullptr, OwnerSlot(owner),
                                      reinterpret_cast<uintptr_t>(world), 0, 0, 0, 0);
    MessageBoxScene* box = GameApp_XuiObjectFromHandle(App_FindScene(g_app, id));
    const uint32_t buttonBar = ButtonBar_Open(owner, buttons, 0);
    ButtonBar_SetAllLabels(buttonBar, first, second, third, "", "", "", "");
    if (box)
    {
        XuiTextElement_SetText(box->titleText, text);
        box->buttonBarScene = buttonBar;
        MessageBox_SetButtonCallbacks(box, onFirst, firstData, onSecond, secondData, onThird, thirdData, notify,
                                 notifyData);
        if (flag)
            box->staysOpen = 1;
    }
    MessageBox_Register(id, owner);
    return id;
}
} // namespace

// 0x8255AFE8. Two buttons; the notify callback hears when the box is replaced.
int32_t MessageBox_ShowYesNo(Profile* owner, void* world, const char16_t* text, const char* yes,
                             MessageBoxCallback onYes, void* yesData, const char* no, MessageBoxCallback onNo,
                             void* noData, MessageBoxNotify notify, void* notifyData, int32_t staysOpen)
{
    return static_cast<int32_t>(ShowMessageBox(owner, world, text, 64, yes, no, "", onYes, yesData, onNo, noData,
                                               nullptr, nullptr, notify, notifyData, staysOpen));
}

// 0x8255B118. Three buttons.
int32_t MessageBox_ShowWithContext(Profile* owner, void* world, const char16_t* text, const char* first,
                                   MessageBoxCallback onFirst, void* firstData, const char* second,
                                   MessageBoxCallback onSecond, void* secondData, const char* third,
                                   MessageBoxCallback onThird, void* thirdData, int32_t staysOpen)
{
    return static_cast<int32_t>(ShowMessageBox(owner, world, text, 8, first, second, third, onFirst, firstData,
                                               onSecond, secondData, onThird, thirdData, nullptr, nullptr, staysOpen));
}

// 0x8255AE48. A message box with only the text and no buttons, such as the storage prompts' waiting box.
uint32_t MessageBox_ShowWithoutButtons(Profile* owner, void* world, const char16_t* text)
{
    const uint32_t id = App_OpenScene(g_app, kMessageBoxScene, nullptr, OwnerSlot(owner),
                                      reinterpret_cast<uintptr_t>(world), 0, 0, 0, 0);
    if (MessageBoxScene* box = GameApp_XuiObjectFromHandle(App_FindScene(g_app, id)))
        XuiTextElement_SetText(box->titleText, text);
    return id;
}

// 0x8255AEE0. One button.
int32_t MessageBox_ShowOneButton(Profile* owner, void* world, const char16_t* text, const char* label,
                                 MessageBoxCallback onPress, void* data)
{
    const uint32_t id = App_OpenScene(g_app, kMessageBoxScene, nullptr, OwnerSlot(owner),
                                      reinterpret_cast<uintptr_t>(world), 0, 0, 0, 0);
    MessageBoxScene* box = GameApp_XuiObjectFromHandle(App_FindScene(g_app, id));
    const uint32_t buttonBar = ButtonBar_Open(owner, 128, 0);
    ButtonBar_SetAllLabels(buttonBar, label, "", "", "", "", "", "");
    if (box)
    {
        XuiTextElement_SetText(box->titleText, text);
        box->buttonBarScene = buttonBar;
        MessageBox_SetOneButtonCallback(box, onPress, data, 0, nullptr, nullptr);
    }
    MessageBox_Register(id, owner);
    return static_cast<int32_t>(id);
}

UIManager* g_uiManager; // 0x82E29610

// 0x826A43F0
MatchSlots::~MatchSlots() = default;

// 0x824CFA98
FriendList::FriendList(MultiplayerSession* party) : party(party)
{
}

// 0x824CF928
FriendList::~FriendList() = default;

namespace
{
void* const kNoHandle = reinterpret_cast<void*>(static_cast<intptr_t>(-1));
} // namespace

void* FriendsEnumerator::operator new(size_t size) noexcept
{
    return Mem_Alloc(static_cast<uint32_t>(size));
}

void FriendsEnumerator::operator delete(void* block)
{
    Mem_Free(block);
}

// 0x826A4688. Starts enumerating at once; a call that fails leaves it done with no friends.
FriendsEnumerator::FriendsEnumerator(MultiplayerSession* party, uint32_t user)
    : user(user), party(party), handle(kNoHandle), friends(party, user)
{
    uint32_t size = 0;
    if (XFriendsCreateEnumerator(this->user, firstFriend, maxFriends, &size, &handle))
    {
        isDone = 1;
        return;
    }
    bufferSize = size;
    buffer = Mem_Alloc(size);
    overlapped = {};
    if (XamEnumerate(handle, buffer, bufferSize, nullptr, &overlapped) != kIoPending)
        isDone = 1;
}

// 0x826A47D0
// 0x826A4778, the deleting form
FriendsEnumerator::~FriendsEnumerator()
{
    if (!isDone)
    {
        XCancelOverlapped(&overlapped);
        if (handle != kNoHandle)
        {
            CloseHandle(handle);
            handle = kNoHandle;
        }
        isDone = 1;
    }
    FriendsEnumerator_Release(this);
}

// 0x826A4858
void FriendsEnumerator_Poll(FriendsEnumerator* enumerator)
{
    if (enumerator->isDone == 1 || enumerator->overlapped.state == kIoPending)
        return;
    uint32_t count = 0;
    const uint32_t result = XGetOverlappedResult(&enumerator->overlapped, &count, true);
    if (result == kIoPending)
        return;
    if (!result && count)
    {
        std::vector<XOnlineFriend>& friends = enumerator->friends.friends;
        friends.resize(count, XOnlineFriend{});
        std::memcpy(friends.data(), enumerator->buffer, count * sizeof(XOnlineFriend));
    }
    enumerator->isDone = 1;
    FriendsEnumerator_Release(enumerator);
}

// 0x826A4948
void FriendsEnumerator_Release(FriendsEnumerator* enumerator)
{
    if (!enumerator->isDone)
        return;
    if (enumerator->buffer)
        Mem_Free(enumerator->buffer);
    enumerator->buffer = nullptr;
    if (enumerator->handle != kNoHandle)
    {
        CloseHandle(enumerator->handle);
        enumerator->handle = kNoHandle;
    }
}

namespace
{
constexpr uint32_t kSentInvite = 0x04000000; // the friend's state: we sent them an invite
constexpr uint32_t kTitleId = 0x4D5307ED;    // this game's

template <typename Pred>
void EraseFriends(FriendList* list, Pred pred)
{
    std::vector<XOnlineFriend>& friends = list->friends;
    friends.erase(std::remove_if(friends.begin(), friends.end(), pred), friends.end());
}

bool SameSession(const XnKid& a, const XnKid& b)
{
    return std::memcmp(a.bytes, b.bytes, sizeof(a.bytes)) == 0;
}
} // namespace

// 0x826A49B0
void FriendList_FilterByState(FriendList* list, uint32_t mask, bool keep)
{
    EraseFriends(list, [=](const XOnlineFriend& item) { return ((item.state & mask) != 0) != keep; });
}

// 0x826A4AE8
void FriendList_RemoveBySessionId(FriendList* list, const XnKid* id)
{
    EraseFriends(list, [=](const XOnlineFriend& item) { return SameSession(item.session, *id); });
}

// 0x826A4C38
void FriendList_RemoveByXuid(FriendList* list, const uint64_t* xuid)
{
    EraseFriends(list, [=](const XOnlineFriend& item) { return item.xuid == *xuid; });
}

// 0x826A4D70
void FriendList_RemoveListed(FriendList* list, const FriendList* other)
{
    EraseFriends(list, [=](const XOnlineFriend& item) {
        return std::any_of(other->friends.begin(), other->friends.end(),
                           [&](const XOnlineFriend& known) { return known.xuid == item.xuid; });
    });
}

// 0x826A4F78
void FriendList_RemoveOtherTitles(FriendList* list)
{
    EraseFriends(list, [](const XOnlineFriend& item) { return item.titleId != kTitleId; });
}

// 0x826A50B0
FriendSessionList::~FriendSessionList() = default;

// 0x826A5110. A friend joins the group whose first friend is in the same session, else starts one.
void FriendSessionList_GroupFriends(FriendSessionList* groups, const FriendList* list)
{
    const XnKid none{};
    groups->groups.clear();
    for (const XOnlineFriend& item : list->friends)
    {
        if (SameSession(item.session, none))
            continue;
        bool grouped = false;
        for (FriendSessionGroup& group : groups->groups)
        {
            const XnKid& session = group.friends.at(0).session;
            if (!SameSession(session, none) && SameSession(session, item.session))
            {
                if (item.state & kSentInvite)
                    group.wasInvited = 1;
                group.friends.push_back(item);
                grouped = true;
            }
        }
        if (!grouped)
        {
            FriendSessionGroup group;
            if (item.state & kSentInvite)
                group.wasInvited = 1;
            group.friends.push_back(item);
            groups->groups.push_back(group);
        }
    }
}

// 0x826A5448
FriendSessionGroup& FriendSessionList_GetGroup(FriendSessionList* groups, uint32_t index)
{
    return groups->groups.at(index);
}

// 0x824C4670. The Xbox sets join's fields and its MatchSlots vtable, then clears all of it but manager.
UIManager::UIManager(MultiplayerSession* party, MultiplayerSession* slaveParty) : party(party), slaveParty(slaveParty), friends(party)
{
    matchmaking = new MatchmakingState();
    matchmaking->manager = this;
    partyMove = new PartyMove();
    partyMove->manager = this;
    partyMove->party = this->party;
    partyMove->slaveParty = this->slaveParty;
    join.manager = this;
}

// 0x824C4550. Leaves matchmaking and partyMove allocated, as the Xbox does.
UIManager::~UIManager() = default;

// 0x824C44D8. Made on first use; the Xbox's atexit destructor is the static's.
UIManager* UIManager_Get()
{
    if (!g_uiManager)
    {
        static UIManager manager(g_partyParty, g_slaveParty);
        g_uiManager = &manager;
    }
    return g_uiManager;
}

// 0x824CB450. Whether, once the session has its first player, a player has userContentPrivilege or isBanned set.
bool Session_HasContentRestrictedPlayer()
{
    if (!g_session.hasFirstPlayer)
        return false;
    for (int32_t i = 0; i < g_session.humanPlayerCount; ++i)
    {
        const Profile* const player = g_session.players[i];
        if (player->userContentPrivilege || player->isBanned)
            return true;
    }
    return false;
}

// 0x824D8C00
bool PartyMove_CanPartyUp(const PartyMove* ui)
{
    const MultiplayerSession* const party = ui->party;
    if (party->state != 5)
        return false;
    if (!party->localMachine || !party->localMachine->isHost)
        return false;
    if (ui->slaveParty->state != 5)
        return false;
    if (static_cast<uint8_t>(PartyFields(party)->matchType.GetLocalValue()) > 1)
        return false;
    if (ui->party->mode != 2 || ui->slaveParty->mode != 2)
        return false;
    return !Session_HasContentRestrictedPlayer();
}

// 0x824D8CE8. Within 15 seconds of the results being stamped, tells the "Slave" match the party's session once;
// otherwise drops the party-up state.
void PartyMove_RequestPartyUp(PartyMove* ui)
{
    constexpr uint64_t kPartyUpTime = 15000;
    if (ui->offersPartyUp && SystemClock_GetInstance()->GetMilliseconds() - ui->offerTime < kPartyUpTime && !ui->wantsPartyUp &&
        PartyMove_CanPartyUp(ui))
    {
        MultiplayerSession* const party = ui->party;
        const XSessionInfo info = party->session->sessionInfo;
        MatchField_WriteSession(ui->slaveParty->localMachine->fields->session(), &info, &party->slots, true);
        ui->wantsPartyUp = 1;
        return;
    }
    ui->wantsPartyUp = 0;
    ui->offersPartyUp = 0;
    ui->offerTime = 0;
    ui->isMoving = 0;
    ui->moveSucceeded = 0;
    ui->moveEnded = 0;
}

// 0x824C94F0. Queues message id without arguments.
void UI_ShowMessageId(UIManager* manager, int32_t id)
{
    UIMessage message;
    message.id = id;
    UI_QueueMessage(manager, std::move(message));
}

// 0x824C9660. Queues message id with the string as its argument.
void UI_ShowMessageWithArg(UIManager* manager, int32_t id, const std::u16string& arg)
{
    UIMessage message;
    message.id = id;
    message.args.push_back(arg);
    UI_QueueMessage(manager, std::move(message));
}

// 0x824C96D8. Queues message id with the two strings as its arguments.
void UI_ShowMessage(UIManager* manager, int32_t id, const std::u16string& firstArg, const std::u16string& secondArg)
{
    UIMessage message;
    message.id = id;
    message.args.push_back(firstArg);
    message.args.push_back(secondArg);
    UI_QueueMessage(manager, std::move(message));
}

// 0x824C9760. Drops some messages for a while after the times the manager keeps, and turns 39 into 40 in one state.
// Only messages 0 and 1 are queued while the overlay's welcomeDone is clear; the Xbox reads it without checking menu.
void UI_QueueMessage(UIManager* manager, UIMessage message)
{
    constexpr uint32_t kFirstMessageDelay = 8250;
    constexpr uint32_t kSecondMessageDelay = 5000;
    const int32_t id = message.id;
    const bool delayed = (id >= 49 && id <= 60) || id == 6 || id == 5 || id == 9 || id == 8;
    if (delayed &&
        static_cast<uint32_t>(SystemClock_GetInstance()->GetMilliseconds()) - static_cast<uint32_t>(manager->rejoinTime) <
            kFirstMessageDelay)
        return;

    if (message.id == 39 && manager->menu)
    {
        const MultiPlayerMenu_MatchTypeMenu_c* state = manager->menu->matchTypeMenu;
        if (state && (state->matchType == 2 || state->matchType == 3))
            message.id = 40;
    }
    const bool delayed2 = message.id == 25 || message.id == 26 || message.id == 27;
    if (delayed2 &&
        static_cast<uint32_t>(SystemClock_GetInstance()->GetMilliseconds()) - static_cast<uint32_t>(manager->partyJoinTime) <
            kSecondMessageDelay)
        return;
    if (message.id == 0 || message.id == 1 || manager->menu->welcomeDone)
        manager->messages.push_back(std::move(message));
}

// 0x824C9D20. The Xbox reads the elements of a null world when every slot is taken.
void UIManager_OnMenuOpened(UIManager* manager)
{
    constexpr uint16_t kCarparkCameraType = 0x33;
    constexpr int32_t kCarparkCameraMode = 3;
    manager->wasBooted = 0;
    manager->isMenuOpen = 1;
    manager->wasLive = 0;
    Camera* const camera = &manager->fallbackCamera;
    Camera_Init(camera, "CarparkFallbackCamera", kCameraFlagUsesAngles);
    camera->aspectMode = kCarparkCameraMode;

    GameWorld* world = nullptr;
    for (const WorldSlot& slot : g_worldSlots)
    {
        if (!slot.sceneId)
        {
            world = slot.world;
            break;
        }
    }
    const LevelElementLists* const lists = world->elementLists;
    const uint16_t id = LevelElements_FindIdByType(lists, kCarparkCameraType, false, 0, true);
    Vec4 position;
    LevelElements_GetPosition(lists, id, &position);
    float rotation[3] = {};
    LevelElements_GetAngles(lists, id, rotation);
    camera->position = position;
    camera->pitch = -rotation[0];
    camera->yaw = rotation[1] + 3.14159274f; // flt_82109804
    camera->roll = rotation[2];
    CameraSystem_AddCamera(0, camera, 0);
}

// 0x824C9E40
void UIManager_OnMenuClosed(UIManager* manager)
{
    CameraSystem_RemoveCamera(&manager->fallbackCamera);
    manager->isMenuOpen = 0;
    manager->createFailed = 0;
    manager->partyNotices.clear();
    manager->messages.clear();
    manager->leavesMultiplayer = 0;
    manager->welcomeDialog = -1;
    manager->matchmaking->startDialogShown = 0;
    MatchSearchRefs_Clear(&manager->party->searches);
    MatchSearchRefs_Clear(&manager->slaveParty->searches);
    if (static_cast<uint32_t>(g_session.playerCount) > 1)
        g_session.playerCount = 1;
    if (static_cast<uint32_t>(g_session.humanPlayerCount) > 1)
        g_session.humanPlayerCount = 1;
    for (int i = 1; i < kSessionPlayerCount; ++i)
    {
        if (Profile* const player = g_session.players[i])
        {
            Player_ReleaseStorage(player);
            g_session.releasedPlayers[i] = player;
        }
        g_session.players[i] = nullptr;
    }
}

// 0x823F1030. Pops the dialog at the front of the queue when it is the one asked for, or any with -1.
bool Dialog_StopCurrent(RingQueueHolder* queue, int32_t dialog)
{
    const RingQueue* ring = queue->queue;
    if (!ring || ring->tail == ring->capacity)
        return false;
    const auto* front = reinterpret_cast<const Dialog*>(ring->data + ring->head * ring->elementSize);
    if (!front)
        return false;
    if (dialog != -1 && front->id != dialog)
        return false;
    Dialog_PopFront(queue);
    return true;
}

// 0x823F0D48. The queued dialog with the id, or null; it walks on from the front without wrapping around the ring.
Dialog* Dialog_FindById(RingQueueHolder* queue, int32_t id)
{
    const RingQueue* ring = queue->queue;
    const bool empty = ring->tail == ring->capacity;
    uint8_t* entry = empty ? nullptr : ring->data + ring->head * ring->elementSize;
    int32_t count = 0;
    if (!empty)
        count = (ring->tail < ring->head ? ring->capacity - ring->head + ring->tail : ring->tail - ring->head) + 1;
    for (int32_t i = 0; i < count; ++i, entry += ring->elementSize)
    {
        if (reinterpret_cast<Dialog*>(entry)->id == id)
            return reinterpret_cast<Dialog*>(entry);
    }
    return nullptr;
}

// 0x823F0CC0. Sends message 10000 to the front dialog when it has holdsOpen set and belongs to the player's slot.
bool Dialog_EndHeldForPlayer(RingQueueHolder* queue, Profile* player)
{
    const RingQueue* const ring = queue->queue;
    if (ring->tail == ring->capacity)
        return false;
    auto* const front = reinterpret_cast<Dialog*>(ring->data + ring->head * ring->elementSize);
    if (!front || !front->holdsOpen)
        return false;
    if (front->playerSlot != Player_SlotFromController(player))
        return false;
    Dialog_ClearLineMessage(front, 10000, false);
    return true;
}

// 0x823F0DE0. Resets the queue's timers and pops every dialog in it.
void Dialog_ClearAll(RingQueueHolder* queue)
{
    for (DialogQueueTimer& timer : static_cast<DialogManager*>(queue)->timers)
    {
        timer.dialogId = 0;
        timer.timeLeft = 0.0f;
    }
    for (uint32_t count = RingQueue_Count(queue); count; --count)
        Dialog_PopFront(queue);
}

// 0x823F11D0. The Xbox releases a null front when the queue is empty.
void Dialog_PopFront(RingQueueHolder* queue)
{
    Dialog_Release(queue, reinterpret_cast<Dialog*>(RingQueue_Front(queue->queue)));
    RingQueue_PopFront(queue->queue);
}

// 0x823EAE78. Tells the world and the dialog's object it ended, then lets go of everything it holds.
void Dialog_Release(RingQueueHolder* queue, Dialog* dialog)
{
    if (dialog->releaseCallback)
        dialog->releaseCallback(dialog);
    struct
    {
        WorldMessage header;
        Dialog* dialog;
    } message;
    WorldMessage_Init(&message, kObjMsgBanjoDialogEnded);
    message.dialog = dialog;
    WorldMessages_Post(dialog->world, &message);
    if (dialog->notifiedObject)
        dialog->notifiedObject->HandleMessage(&message);

    if (dialog->pad)
    {
        World_DetachPad(static_cast<GameWorld*>(queue->owner), dialog->pad);
        dialog->pad->destroy(dialog->pad);
        dialog->pad = nullptr;
    }
    if (dialog->closedReturnUi)
    {
        IngameView_HideReturnUI(g_app->layoutStack, Session_GetLocalPlayerInSlot(dialog->playerSlot, false), 0);
        dialog->closedReturnUi = 0;
    }
    if (dialog->usesCamera)
    {
        DialogManager* const owner = dialog->queue;
        if (owner->cameraDialogId == dialog->id)
        {
            CameraSystem_RemoveCamera(&owner->camera);
            owner->cameraDialogId = -1;
        }
    }
    Dialog_EndCutscene(dialog);
    if (dialog->holdsCutCamera)
    {
        CutCamQueue* const cutCams = dialog->world->cutCams;
        if (cutCams->queue && RingQueue_Front(cutCams->queue))
            CutCamQueue_PopFront(cutCams);
        dialog->holdsCutCamera = 0;
    }
    if (dialog->locText.data)
    {
        Asset_Release(dialog->locText.data);
        dialog->locText.data = nullptr;
    }
    if (dialog->boxIsShown)
    {
        DialogSpeechBox_Hide(&dialog->speechBox, Session_GetLocalPlayerInSlot(dialog->playerSlot, false));
        dialog->boxIsShown = 0;
    }
    Dialog_ReleaseActors(dialog);
    if (dialog->lines)
    {
        Mem_Free(dialog->lines);
        dialog->lines = nullptr;
    }
    if (dialog->isHoldingWorld)
    {
        EntityGroupPauses_HoldOrRelease(&dialog->world->holds, 0xFFFF, 1);
        dialog->isHoldingWorld = 0;
    }
    if (dialog->changedTimeScale)
    {
        dialog->world->clock.timeScale = dialog->savedTimeScale;
        dialog->changedTimeScale = 0;
    }
    if (dialog->textValues)
    {
        Mem_Free(dialog->textValues);
        dialog->textValues = nullptr;
    }
    for (Entity** it = InlineArray_Begin<Entity*>(dialog->hiddenEntities); it < InlineArray_End<Entity*>(dialog->hiddenEntities); ++it)
    {
        Entity* const entity = *it;
        if (entity->hiddenCount)
        {
            --entity->hiddenCount;
            LevelScript_RecordVisibility(entity);
        }
    }
    InlineArray_Free(&dialog->hiddenEntities);
    MovingPart** const lastPart = InlineArray_End<MovingPart*>(dialog->hiddenParts);
    for (MovingPart** it = InlineArray_Begin<MovingPart*>(dialog->hiddenParts); it < lastPart; ++it)
    {
        ModelInstanceAttachment* const attachment = (*it)->attachment;
        if (attachment && (attachment->flags & 0x10000000 || attachment->flags & 0x08000000))
            attachment->flags &= ~0x08000000u;
    }
    InlineArray_Free(&dialog->hiddenParts);
}

// 0x823EBA60. Takes the cutscene's camera out and ends it, marks the playing line, then clears the speech box.
void Dialog_EndCutscene(Dialog* dialog)
{
    if (!dialog->cutscene)
        return;
    CameraSystem_RemoveCamera(&dialog->queue->cutsceneCamera);
    const int32_t line = dialog->lineIndex;
    Array* const lines = dialog->lines;
    // The Xbox checks the next line but marks the playing one, writing before the array when that's -1.
    if (line >= 0 && line + 1 < static_cast<int32_t>((lines->end - lines->begin) / lines->elementSize))
        reinterpret_cast<DialogLine*>(lines->begin + lines->elementSize * line)->wasStarted = 1;
    Cutscene_End(dialog->cutscene, dialog->world->cutscenePlayer);
    dialog->cutscene = nullptr;
    DialogSpeechBox_SetGrowsToText(&dialog->speechBox, Session_GetLocalPlayerInSlot(dialog->playerSlot, false), 0);
}

// 0x823EBF50. Stops the anims the dialog played on its actors and drops its references to them.
void Dialog_ReleaseActors(Dialog* dialog)
{
    for (int i = 0; i < 33; ++i)
    {
        DialogActorState& slot = dialog->actors[i];
        if (Entity* const actor = slot.actor)
        {
            if (slot.playsAnims)
            {
                if (i == 0)
                    Avatar_ClearAnimLayer(actor, 3);
                Avatar_ClearAnimLayer(actor, 1);
                if (dialog->hasStarted && dialog->playsTalkAnims && --actor->dialogCount == 0)
                {
                    actor->unkBDD = 0;
                    if (actor->mind)
                        actor->mind->focusEntity = nullptr;
                }
                actor->isDialogOver = 1;
            }
            slot.actor = nullptr;
        }
        if (LoadedDialogActor* const shared = slot.loadedActor)
        {
            if (--shared->referenceCount == 0)
            {
                Asset_Release(shared->asset);
                Mem_Free(shared);
            }
            slot.loadedActor = nullptr;
        }
        if (slot.standIn)
        {
            Entity_RemoveWithChildren(slot.standIn, 0);
            slot.standIn = nullptr;
        }
    }
}

// 0x823AE570. Sets the frontend callbacks, which the Xbox copies in as one 36-byte block, and the frontend sounds.
// Then creates and starts the app, and the callback context.
void FrontendUi_Init()
{
    AssetId id = 0;
    NamedAssets_Find("frontend_sfx", &id);
    g_frontendCreateContext = nullptr;
    dword_82E19A40 = nullptr;
    g_frontendOnUpdate = nullptr;
    g_frontendOnDraw = nullptr;
    g_frontendFilterMessage = nullptr;
    g_frontendOnWorldInit = nullptr;
    g_frontendOnWorldDestroy = DoNothingFrontend;
    dword_82E19A58 = nullptr;
    g_frontendCreateApp = GameApp_Create;
    g_firstPlayerPad = kSharedSceneSlot;
    if (id)
    {
        if (void* data = Asset_Get(&id, 1))
        {
            LoadSoundTable(data, g_frontendSounds);
            Asset_Release(data);
        }
    }

    g_previousUiPauseHolds = 0;
    g_uiPauseHolds = 0;
    if (g_frontendCreateApp)
    {
        g_frontendCreateApp(g_frontendContext, &g_app);
        if (g_app)
            GameApp_Start(g_app);
    }
    g_frontendContext = nullptr;
    g_uiWorld = nullptr;
    if (g_frontendCreateContext)
        g_frontendContext = g_frontendCreateContext();
    g_isUpdatingUi = 0;
}
