#include "game/settings_menus.h"

#include <iterator>
#include <memory>
#include <string>

#include "core/asset_id.h"
#include "core/caff.h"
#include "core/io/file_requests.h"
#include "core/io/file_streamer.h"
#include "core/memory.h"
#include "core/string_util.h"
#include "game/achievements.h"
#include "game/anim_events.h"
#include "game/audio.h"
#include "game/audio_main.h"
#include "game/dialog_camera.h"
#include "game/display.h"
#include "game/game_globals.h"
#include "game/localization.h"
#include "game/named_assets.h"
#include "game/profiles.h"
#include "game/session.h"
#include "game/ui.h"
#include "libraries/xui.h"

namespace
{
constexpr int32_t kAudioSettingsScene = 25;
constexpr int32_t kDisplaySettingsScene = 26;
constexpr int32_t kFakePauseScreenScene = 80;
constexpr const char* kFakePauseSection = "pause"; // off_82D8C054[0]
constexpr uint8_t kSharedSlot = 255;
constexpr int32_t kTextSize = 256;
constexpr const char16_t* kGameButton = u"gameSettingsButton";
constexpr const char16_t* kGraphicsButton = u"graphicsButton";

constexpr uint32_t kMessageNotify = 14;
constexpr int32_t kNotifyFocusMoved = 4;
constexpr int32_t kNotifySliderMoved = 11;

constexpr int32_t kSelectSound = 0; // frontend sound 0
constexpr int32_t kMoveSound = 2;   // frontend sound 2

// VolumeSlider_SetTextAndIcon's kinds.
constexpr int32_t kSliderMusic = 0;
constexpr int32_t kSliderSfx = 1;
constexpr int32_t kSliderSpeech = 2;
constexpr int32_t kSliderBrightness = 3;
constexpr int32_t kSliderContrast = 4;

// Profile::counters's indices the sliders keep.
constexpr int32_t kCounterBrightness = 242;
constexpr int32_t kCounterContrast = 243;
constexpr int32_t kCounterSpeechVolume = 244;
constexpr int32_t kCounterSfxVolume = 245;
constexpr int32_t kCounterMusicVolume = 246;

// The speaker LoadedDialogActor_CreateForObjectType gives the speech slider, its talk set and long page cue.
constexpr int32_t kSpeechSliderSpeaker = 9;
constexpr int32_t kSpeechSliderSet = 2;
constexpr int32_t kLongPageCue = 2;

// A ControlSettings row, 28 bytes on the Xbox.
struct ControlSettingsRow
{
    const char* icon;
    const char* text;
    const char* onText;
    const char* offText;
    uint32_t flag;  // set 1's flag it toggles
    int32_t invert; // set to tick it while the flag is clear
    int32_t unk18;
};

// 0x82D8BE78
const ControlSettingsRow kControlSettingsRows[3] = {
    {"controlsettingsrumble", "pause_controlsettingsrumble", "pause_toggleon", "pause_toggleoff", 0x40, 1, 0},
    {"controlsettingsinverty", "pause_controlsettingsinverty", "pause_toggleyes", "pause_toggleno", 0x3F, 0, 0},
    {"controlsettingsinvertx", "pause_controlsettingsinvertx", "pause_toggleyes", "pause_toggleno", 0x3E, 0, 0},
};

Profile* Owner(const UIScene* scene)
{
    return scene->userIndex == kSharedSlot ? g_session.players[0] : Profile_FindLocal(scene->userIndex);
}

bool FlagSet(const ProfileVolatileData* flags, uint32_t flag)
{
    return (flags->data[flag >> 3] & (1u << (flag & 7))) != 0;
}

void PlaySound(int32_t sound)
{
    Audio_PlayCueFromTable(g_frontendSounds, sound);
}

// Keeps a slider's value in the profile's counter, noting the time when it changed.
void KeepValue(Profile* owner, int32_t counter, int32_t value)
{
    if (!owner || owner->counters[counter] == value)
        return;
    owner->counters[counter] = value;
    Player_NoteProgressTime(owner);
}

// A display slider's value, 0 to 100, for a level of 0.75 to 1.25.
int32_t DisplaySliderValue(float level)
{
    return static_cast<int32_t>((level - 0.75f) * 2.0f * 100.0f);
}

float DisplayLevel(int32_t value)
{
    return static_cast<float>(value) * 0.01f * 0.5f + 0.75f;
}
} // namespace

void* g_audioSettingsClass;       // 0x82E10270
void* g_audioSettingsBaseClass;   // 0x82E1026C
void* g_controlSettingsClass;     // 0x82E10298
void* g_controlSettingsBaseClass; // 0x82E10294
void* g_displaySettingsClass;     // 0x82E102A0
void* g_displaySettingsBaseClass; // 0x82E1029C
void* g_fakePauseScreenClass;     // 0x82E102A8
void* g_fakePauseScreenBaseClass; // 0x82E102A4

// 0x8255DD28
int32_t AudioSettings_CreateInstance(void* object, void** instance)
{
    *instance = nullptr;
    auto* const scene = new AudioSettings();
    if (!scene)
        return static_cast<int32_t>(0x8007000Eu);
    scene->object = object;
    *instance = scene;
    return 0;
}

AudioSettings::AudioSettings() : UIScene(kAudioSettingsScene)
{
    skipsDisabledControls = 1;
}

// 0x8255DDD0. A focus move relabels the bar; a slider's move goes to AudioSettings_OnSliderMoved.
int32_t AudioSettings::ProcessMessage(XuiMessage* message)
{
    if (message->id == kMessageNotify)
    {
        const auto* const notify = static_cast<const XuiNotifyData*>(message->payload);
        if (notify->kind == kNotifyFocusMoved)
        {
            if (buttonBarScene != kNoScene)
                AudioSettings_UpdateButtonBar(this);
            PlaySound(kMoveSound);
            message->isHandled = 1;
            return 0;
        }
        if (notify->kind == kNotifySliderMoved)
            return AudioSettings_OnSliderMoved(this, notify->source, static_cast<const int32_t*>(notify->payload), &message->isHandled);
    }
    return UIScene::ProcessMessage(message);
}

// 0x8255DE80. Sets the sliders from the volumes, all disabled until one is picked.
int32_t AudioSettings::OnInit(const void* data)
{
    const auto* const params = static_cast<const SettingsParams*>(data);
    buttonBarScene = params->buttonBarScene;
    backLabel = params->backLabel;
    XuiElementGetChildById(object, u"speechVolumeSlider", &speechVolumeSlider);
    XuiElementGetChildById(object, u"sfxVolumeSlider", &sfxVolumeSlider);
    XuiElementGetChildById(object, u"musicVolumeSlider", &musicVolumeSlider);
    VolumeSlider_SetTextAndIcon(&speechVolumeSlider, kSliderSpeech);
    VolumeSlider_SetTextAndIcon(&sfxVolumeSlider, kSliderSfx);
    VolumeSlider_SetTextAndIcon(&musicVolumeSlider, kSliderMusic);
    XuiSliderSetValue(sfxVolumeSlider, static_cast<int32_t>(g_sfxVolume * 100.0f));
    XuiSliderSetValue(speechVolumeSlider, static_cast<int32_t>(g_speechVolume * 100.0f));
    XuiSliderSetValue(musicVolumeSlider, static_cast<int32_t>(g_musicVolume * 100.0f));
    XuiElementSetShow(speechVolumeSlider, 1);
    XuiElementSetShow(sfxVolumeSlider, 1);
    XuiElementSetShow(musicVolumeSlider, 1);
    XuiSend_XM_CONTROL_SET_ENABLE(speechVolumeSlider, 0);
    XuiSend_XM_CONTROL_SET_ENABLE(sfxVolumeSlider, 0);
    XuiSend_XM_CONTROL_SET_ENABLE(musicVolumeSlider, 0);
    XuiElement_FocusForUser(speechVolumeSlider, userIndex);
    AudioSettings_UpdateButtonBar(this);
    speechSpeaker = LoadedDialogActor_CreateForObjectType(kSpeechSliderSpeaker);
    speechCue = nullptr;
    return 1;
}

// 0x8255DFF8. Lets the icons and the speaker go, and stops its line.
void AudioSettings::OnDestroy()
{
    VolumeSlider_ReleaseIcon(kSliderSpeech);
    VolumeSlider_ReleaseIcon(kSliderSfx);
    VolumeSlider_ReleaseIcon(kSliderMusic);
    if (speechSpeaker)
    {
        if (--speechSpeaker->referenceCount == 0)
        {
            Asset_Release(speechSpeaker->asset);
            Mem_Free(speechSpeaker);
        }
        speechSpeaker = nullptr;
    }
    if (speechCue)
    {
        Audio_StopCue(speechCue, 1);
        speechCue = nullptr;
    }
}

// The vtable holds ReturnZero itself here.
int32_t AudioSettings::OnPressing(void*, int32_t, uint8_t)
{
    return 0;
}

// 0x8255E078
void AudioSettings_SetMovingSlider(AudioSettings* scene, int32_t editing)
{
    scene->isMovingSlider = editing;
    if (editing)
    {
        scene->movingSlider = XuiElementGetUserFocus(scene->userIndex);
        XuiSend_XM_CONTROL_SET_ENABLE(scene->movingSlider, 1);
        XuiElement_SetNavUpDown(scene->movingSlider, u"", u"");
        PlaySound(kSelectSound);
        AudioSettings_UpdateButtonBar(scene);
        return;
    }

    if (scene->movingSlider == scene->speechVolumeSlider)
        XuiElement_SetNavUpDown(scene->speechVolumeSlider, u"", u"sfxVolumeSlider");
    else if (scene->movingSlider == scene->sfxVolumeSlider)
        XuiElement_SetNavUpDown(scene->sfxVolumeSlider, u"speechVolumeSlider", u"musicVolumeSlider");
    else if (scene->movingSlider == scene->musicVolumeSlider)
        XuiElement_SetNavUpDown(scene->musicVolumeSlider, u"sfxVolumeSlider", u"");
    XuiSend_XM_CONTROL_SET_ENABLE(scene->sfxVolumeSlider, 0);
    XuiSend_XM_CONTROL_SET_ENABLE(scene->speechVolumeSlider, 0);
    XuiSend_XM_CONTROL_SET_ENABLE(scene->musicVolumeSlider, 0);
    PlaySound(kSelectSound);
    if (scene->speechCue)
    {
        Audio_StopCue(scene->speechCue, 1);
        scene->speechCue = nullptr;
    }
    AudioSettings_UpdateButtonBar(scene);
}

// 0x8255E1B0
void AudioSettings_UpdateButtonBar(AudioSettings* scene)
{
    void* const focus = XuiElementGetUserFocus(scene->userIndex);
    const uint32_t bar = scene->buttonBarScene;
    if (bar == kNoScene)
        return;
    const char* back = "";
    if (scene->isMovingSlider)
    {
        ButtonBar_SetALabel(bar, "confirm");
    }
    else
    {
        if (focus == scene->sfxVolumeSlider)
            ButtonBar_SetALabel(bar, "changesfxvolume");
        else if (focus == scene->speechVolumeSlider)
            ButtonBar_SetALabel(bar, "changespeechvolume");
        else if (focus == scene->musicVolumeSlider)
            ButtonBar_SetALabel(bar, "changemusicvolume");
        back = scene->backLabel;
    }
    ButtonBar_SetBLabel(scene->buttonBarScene, back);
    ButtonBar_SetXLabel(scene->buttonBarScene, "");
    ButtonBar_SetYLabel(scene->buttonBarScene, "");
}

// 0x8255E290. The speech slider also plays a line while it moves; the sfx one a sound.
int32_t AudioSettings_OnSliderMoved(AudioSettings* scene, void* source, const int32_t* data, int32_t* handled)
{
    Profile* const owner = Owner(scene);
    if (!scene->isMovingSlider)
    {
        *handled = 0;
        return 0;
    }

    const int32_t value = *data;
    if (source == scene->speechVolumeSlider)
    {
        if (g_audioReady)
        {
            g_speechVolume = static_cast<float>(value) * 0.01f;
            Audio_FadeCategory("Speech", g_speechVolume, 0.0f);
        }
        KeepValue(owner, kCounterSpeechVolume, value);
        if (scene->speechCue && !AudioEmitter_IsHandlePlaying(scene->speechCue))
            scene->speechCue = nullptr;
        if (!scene->speechCue && scene->speechSpeaker && scene->speechSpeaker->voiceCues[kSpeechSliderSet])
        {
            // The Xbox passes a leftover r4 as the workspace.
            const AssetId* const cue = scene->speechSpeaker->voiceCues[kSpeechSliderSet] + kLongPageCue;
            if (Audio_CueExists(*cue))
                scene->speechCue = Audio_PlayCueHash(cue, 0, 1.0f);
        }
    }
    else if (source == scene->sfxVolumeSlider)
    {
        if (g_audioReady)
        {
            g_sfxVolume = static_cast<float>(value) * 0.01f;
            Audio_FadeCategory("Sfx", g_sfxVolume, 0.0f);
        }
        KeepValue(owner, kCounterSfxVolume, value);
        PlaySound(kMoveSound);
    }
    else if (source == scene->musicVolumeSlider)
    {
        if (g_audioReady)
        {
            g_musicVolume = static_cast<float>(value) * 0.01f;
            Audio_FadeCategory("Music", g_musicVolume, 0.0f);
        }
        KeepValue(owner, kCounterMusicVolume, value);
    }
    return 0;
}

// 0x825604A8
int32_t ControlSettings_CreateInstance(void* object, void** instance)
{
    *instance = nullptr;
    auto* const list = new ControlSettings();
    if (!list)
        return static_cast<int32_t>(0x8007000Eu);
    list->object = object;
    *instance = list;
    return 0;
}

// 0x82560528 is the deleting form: the base's destructor, then Mem_Free.
ControlSettings::~ControlSettings() = default;

// The vtable holds XuiClassList_HandleMessageAndCount itself here.
int32_t ControlSettings::HandleMessage(XuiMessage* message)
{
    return XuiClassList_HandleMessageAndCount(this, message);
}

// 0x82560580. The row's text, its icon in column 1, and its tick.
int32_t ControlSettings::FillItem(int32_t index, GameListItem* item)
{
    char16_t text[kTextSize] = {};
    const ControlSettingsRow& row = kControlSettingsRows[index];
    GameText_GetFrontEnd(row.text, text, kTextSize, 1);
    ListItem_SetText(item, 0, text);
    AssetId icon = 0;
    if (NamedAssets_Find(row.icon, &icon))
        ListItem_SetImageAsset(item, 1, &icon);
    ControlSettings_UpdateTick(this, index);
    return 1;
}

// 0x82CC58A8, shared
int32_t ControlSettings::GetItemCount()
{
    return itemCount;
}

// 0x82560628
void ControlSettings_ToggleSelected(ControlSettings* list)
{
    const int32_t index = XuiList_GetCurrentItem(list->object);
    Profile* const profile = list->playerSlot == kSharedSlot ? g_session.players[0] : Profile_FindLocal(list->playerSlot);
    const uint32_t flag = kControlSettingsRows[index].flag;
    if (FlagSet(profile->globalFlags, flag))
        Player_ClearProgressBit(profile, 1, flag);
    else
        Player_SetFlag(profile, 1, flag, true);
    ControlSettings_UpdateTick(list, index);
    PlaySound(kSelectSound);
}

// 0x825606F8
void ControlSettings_UpdateTick(ControlSettings* list, int32_t index)
{
    const Profile* const profile =
        list->playerSlot == kSharedSlot ? g_session.players[0] : Profile_FindLocal(list->playerSlot);
    const ControlSettingsRow& row = kControlSettingsRows[index];
    bool on = FlagSet(profile->globalFlags, row.flag);
    if (row.invert)
        on = !on;
    void* visual = nullptr;
    XuiControlGetVisual(XuiList_GetItemControl(list->object, index), &visual);
    void* tick = nullptr;
    XuiElementGetChildById(visual, u"tick", &tick);
    XuiElementSetShow(tick, on);
}

namespace
{
void SetStringProperty(void* object, const char16_t* name, const char16_t* text)
{
    uint32_t id = 0;
    XUIElementPropVal value{};
    XUIElementPropVal_Init(&value);
    XUIElementPropVal_SetString(&value, text);
    XuiObjectGetPropertyId(object, name, &id);
    XuiObjectSetProperty(object, id, 0, &value);
    XUIElementPropVal_Clear(&value);
}

void MoveDown(void* element, float distance)
{
    Vec4 position{};
    XuiElementGetPosition(element, &position);
    position.y += distance;
    XuiElement_SetPositionFromHandle(element, &position);
}

// An icon on the button, where the sliders have theirs; a button has no place for one.
void AddIcon(OptionsButton* button, const char* name, float height)
{
    constexpr float kSize = 0.9f; // these are parts of the button's height
    constexpr float kLeft = 0.05f;
    constexpr float kRaised = 0.1f;
    constexpr uint32_t kFitCentred = 0x10;
    AssetId id = 0;
    if (!NamedAssets_Find(name, &id))
        return;
    button->icon = Asset_Get(&id, 0);
    void* image = nullptr;
    if (!button->icon || XuiCreateObject(u"XuiImage", &image) < 0 || !image)
        return;
    XuiElementAddChild(button->button, image);
    const float side = height * kSize;
    const Vec4 position{height * kLeft, (height - side) * 0.5f - height * kRaised, 0.0f, 0.0f};
    XuiElement_SetPositionFromHandle(image, &position);
    XuiElementSetBounds(image, side, side);
    uint32_t property = 0;
    XUIElementPropVal value{};
    XUIElementPropVal_Init(&value);
    XUIElementPropVal_SetUint(&value, kFitCentred);
    XuiObjectGetPropertyId(image, u"SizeMode", &property);
    XuiObjectSetProperty(image, property, 0, &value);
    XUIElementPropVal_Clear(&value);
    char16_t path[64];
    WString_Printf(path, std::size(path), u"%s%X#", u"dbtexture://", Caff_Address(button->icon));
    XuiImageElement_SetImagePath(image, path);
}

// As big as the contrast slider and level with it.
void AddButton(DisplaySettingsScene* scene, OptionsButton* added, const char16_t* id, GraphicsPage page,
               const char* icon, float y)
{
    void* parent = nullptr;
    void* button = nullptr;
    XuiElementGetParent(scene->contrastSlider, &parent);
    if (!parent || XuiCreateObject(u"XuiButton", &button) < 0 || !button)
        return;
    XuiElementAddChild(parent, button);
    SetStringProperty(button, u"Id", id);
    SetStringProperty(button, u"Visual", u"list_pause_menu_item");
    added->button = button;

    float width = 0.0f;
    float height = 0.0f;
    XuiElementGetBounds(scene->contrastSlider, &width, &height);
    Vec4 position{};
    XuiElementGetPosition(scene->contrastSlider, &position);
    position.y = y;
    XuiElement_SetPositionFromHandle(button, &position);
    XuiElementSetBounds(button, width, height);
    XuiControlSetText_Inline(button, GraphicsOptions_Title(page));
    AddIcon(added, icon, height);
}

// The buttons go under the sliders, the first in the big font option's place. All rows move closer together, to
// take little more room than the options did.
void AddOptionsButtons(DisplaySettingsScene* scene)
{
    constexpr float kOldRows = 3.0f;
    float width = 0.0f;
    float height = 0.0f;
    XuiElementGetBounds(scene->contrastSlider, &width, &height);
    Vec4 first{};
    Vec4 second{};
    Vec4 last{};
    XuiElementGetPosition(scene->brightnessSlider, &first);
    XuiElementGetPosition(scene->contrastSlider, &second);
    XuiElementGetPosition(scene->bigFontButton, &last);
    const float top = first.y - height * 0.5f;
    const float apart = (last.y - first.y + height) / kOldRows;
    MoveDown(scene->brightnessSlider, top - first.y);
    MoveDown(scene->contrastSlider, top + apart - second.y);
    AddButton(scene, &scene->gameButton, kGameButton, GraphicsPage::Game, "pausemenugamesettings", top + 2.0f * apart);
    AddButton(scene, &scene->graphicsButton, kGraphicsButton, GraphicsPage::Options, "pausemenudisplaysettings",
              top + 3.0f * apart);

    XuiElement_SetNavUpDown(scene->contrastSlider, u"displayBrightnessSlider", kGameButton);
    if (scene->gameButton.button)
        XuiElement_SetNavUpDown(scene->gameButton.button, u"displayContrastSlider", kGraphicsButton);
    if (scene->graphicsButton.button)
        XuiElement_SetNavUpDown(scene->graphicsButton.button, kGameButton, u"");
}
} // namespace

// 0x825607F8
int32_t DisplaySettings_CreateInstance(void* object, void** instance)
{
    *instance = nullptr;
    auto* const scene = new DisplaySettingsScene();
    if (!scene)
        return static_cast<int32_t>(0x8007000Eu);
    scene->object = object;
    *instance = scene;
    return 0;
}

DisplaySettingsScene::DisplaySettingsScene() : UIScene(kDisplaySettingsScene)
{
    skipsDisabledControls = 0;
    skipsHiddenControls = 1;
}

// 0x825608A8. A focus move relabels the bar; a slider's move goes to DisplaySettings_OnSliderChanged.
int32_t DisplaySettingsScene::ProcessMessage(XuiMessage* message)
{
    if (message->id == kMessageNotify)
    {
        const auto* const notify = static_cast<const XuiNotifyData*>(message->payload);
        if (notify->kind == kNotifyFocusMoved)
        {
            if (buttonBarScene != kNoScene)
                DisplaySettings_UpdateButtonPrompts(this);
            PlaySound(kMoveSound);
            message->isHandled = 1;
            return 0;
        }
        if (notify->kind == kNotifySliderMoved)
            return DisplaySettings_OnSliderChanged(this, notify->source, static_cast<const int32_t*>(notify->payload),
                                                   &message->isHandled);
    }
    return UIScene::ProcessMessage(message);
}

// 0x82560958. Sets the sliders from the gamma levels. The Xbox has the big font toggle here in the main menu.
int32_t DisplaySettingsScene::OnInit(const void* data)
{
    const auto* const params = static_cast<const SettingsParams*>(data);
    buttonBarScene = params->buttonBarScene;
    backLabel = params->backLabel;
    XuiElementGetChildById(object, u"displayBrightnessSlider", &brightnessSlider);
    XuiElementGetChildById(object, u"displayContrastSlider", &contrastSlider);
    XuiElementGetChildById(object, u"useBigFontButton", &bigFontButton);
    XuiElementGetChildById(object, u"tickBox", &tickBox);
    XuiElementGetChildById(object, u"tick", &tick);
    XuiElementGetChildById(object, u"aButton", &aButton);
    VolumeSlider_SetTextAndIcon(&brightnessSlider, kSliderBrightness);
    VolumeSlider_SetTextAndIcon(&contrastSlider, kSliderContrast);
    XuiElementSetShow(bigFontButton, 0);
    XuiElementSetShow(tick, 0);
    XuiElementSetShow(tickBox, 0);

    XuiSliderSetValue(brightnessSlider, DisplaySliderValue(g_displayBrightness));
    XuiSliderSetValue(contrastSlider, DisplaySliderValue(g_displayContrast));
    XuiElementSetShow(brightnessSlider, 1);
    XuiElementSetShow(contrastSlider, 1);
    XuiSend_XM_CONTROL_SET_ENABLE(brightnessSlider, 0);
    XuiSend_XM_CONTROL_SET_ENABLE(contrastSlider, 0);
    AddOptionsButtons(this);
    void* const startButton = params->startPage == GraphicsPage::Game ? gameButton.button : graphicsButton.button;
    XuiElement_FocusForUser(params->startsOnButton && startButton ? startButton : brightnessSlider, userIndex);
    XuiSend_XM_CONTROL_SET_ENABLE(aButton, 1);
    DisplaySettings_UpdateButtonPrompts(this);
    return 1;
}

// 0x82560C28
void DisplaySettingsScene::OnDestroy()
{
    VolumeSlider_ReleaseIcon(kSliderBrightness);
    VolumeSlider_ReleaseIcon(kSliderContrast);
    for (OptionsButton* const each : {&gameButton, &graphicsButton})
    {
        if (each->icon)
            Asset_Release(each->icon);
        each->icon = nullptr;
    }
}

void* DisplaySettingsScene::OnNavigate(void* target, void* from)
{
    const bool isButton = target && (target == gameButton.button || target == graphicsButton.button);
    return isButton && from == brightnessSlider ? contrastSlider : target;
}

bool DisplaySettings_IsOptionsPress(const DisplaySettingsScene* scene, const void* source, const void* aButton,
                                    GraphicsPage* page)
{
    if (!scene || scene->isMovingSlider)
        return false;
    const void* const pressed = source == aButton ? XuiElementGetUserFocus(scene->userIndex) : source;
    if (!pressed || (pressed != scene->gameButton.button && pressed != scene->graphicsButton.button))
        return false;
    *page = pressed == scene->gameButton.button ? GraphicsPage::Game : GraphicsPage::Options;
    return true;
}

// 0x82560D38. The Xbox toggles the big font here; all presses go on to the scene it's in.
int32_t DisplaySettingsScene::OnPressing(void*, int32_t, uint8_t)
{
    return 0;
}

// 0x82560C58
void DisplaySettings_SetSliderEditing(DisplaySettingsScene* scene, int32_t editing)
{
    scene->isMovingSlider = editing;
    if (editing)
    {
        scene->movingSlider = XuiElementGetUserFocus(scene->userIndex);
        XuiSend_XM_CONTROL_SET_ENABLE(scene->movingSlider, 1);
        XuiElement_SetNavUpDown(scene->movingSlider, u"", u"");
    }
    else
    {
        if (scene->movingSlider == scene->brightnessSlider)
            XuiElement_SetNavUpDown(scene->brightnessSlider, u"", u"displayContrastSlider");
        else if (scene->movingSlider == scene->contrastSlider)
            XuiElement_SetNavUpDown(scene->contrastSlider, u"displayBrightnessSlider", kGameButton);
        XuiSend_XM_CONTROL_SET_ENABLE(scene->brightnessSlider, 0);
        XuiSend_XM_CONTROL_SET_ENABLE(scene->contrastSlider, 0);
    }
    PlaySound(kSelectSound);
    DisplaySettings_UpdateButtonPrompts(scene);
}

// 0x82560DF8. Only A and B are labelled.
void DisplaySettings_UpdateButtonPrompts(DisplaySettingsScene* scene)
{
    void* const focus = XuiElementGetUserFocus(scene->userIndex);
    const uint32_t bar = scene->buttonBarScene;
    if (bar == kNoScene)
        return;
    if (scene->isMovingSlider)
    {
        ButtonBar_SetALabel(bar, "confirm");
        ButtonBar_SetBLabel(scene->buttonBarScene, "");
        return;
    }
    if (focus == scene->brightnessSlider)
        ButtonBar_SetALabel(bar, "changedisplaybrightness");
    else if (focus == scene->contrastSlider)
        ButtonBar_SetALabel(bar, "changedisplaycontrast");
    else if (focus && (focus == scene->gameButton.button || focus == scene->graphicsButton.button))
        ButtonBar_SetALabel(bar, "select");
    ButtonBar_SetBLabel(scene->buttonBarScene, scene->backLabel);
}

// 0x82560EB0. The gamma follows the slider and the player keeps its value.
int32_t DisplaySettings_OnSliderChanged(DisplaySettingsScene* scene, void* source, const int32_t* data,
                                        int32_t* handled)
{
    Profile* const owner = Owner(scene);
    if (!scene->isMovingSlider)
    {
        *handled = 0;
        return 0;
    }

    float* level = nullptr;
    int32_t counter = 0;
    if (source == scene->brightnessSlider)
    {
        level = &g_displayBrightness;
        counter = kCounterBrightness;
    }
    else if (source == scene->contrastSlider)
    {
        level = &g_displayContrast;
        counter = kCounterContrast;
    }
    else
    {
        return 0;
    }

    const float wanted = DisplayLevel(*data);
    if (*level != wanted)
    {
        *level = wanted;
        GammaRamp_Update();
    }
    KeepValue(owner, counter, *data);
    *handled = 1;
    return 0;
}

// 0x82561018
int32_t FakePauseScreen_CreateInstance(void* object, void** instance)
{
    *instance = nullptr;
    auto* const scene = new FakePauseScreen();
    if (!scene)
        return static_cast<int32_t>(0x8007000Eu);
    scene->object = object;
    *instance = scene;
    return 0;
}

FakePauseScreen::FakePauseScreen() : UIScene(kFakePauseScreenScene)
{
    AssetId id = 0;
    NamedAssets_Find("frontend_loctext", &id);
    LocTextReader_Open(&frontendText, &id, "frontend");
    skipsDisabledControls = 1;
}

// 0x82561108. The caption's own text names its key, "pause_" and the text. The Xbox prints the key with "%s_%ls"
// into 64 bytes; the texts are ASCII, narrowed one by one here.
int32_t FakePauseScreen::OnInit(const void*)
{
    constexpr int32_t kKeySize = 64;
    constexpr int32_t kCaptionSize = 2048;
    XuiElementGetChildById(object, u"fakePauseCaption", &captionText);
    std::string key = std::string(kFakePauseSection) + "_";
    for (const char16_t* c = XuiTextElement_GetText(captionText); *c; ++c)
        key += static_cast<char>(*c);
    if (key.size() > kKeySize - 1)
        key.resize(kKeySize - 1);
    auto caption = std::make_unique<char16_t[]>(kCaptionSize);
    LocTextReader_Get(&frontendText, key.c_str(), caption.get(), kCaptionSize, 1);
    XuiTextElement_SetText(captionText, caption.get());
    return 1;
}

// 0x825610C8
void FakePauseScreen::OnDestroy()
{
    if (frontendText.data)
    {
        Asset_Release(frontendText.data);
        frontendText.data = nullptr;
    }
}
