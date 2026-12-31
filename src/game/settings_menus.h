#pragma once

#include <cstdint>

#include "game/app.h"
#include "game/graphics_options.h"
#include "game/localization.h"
#include "game/xui_list.h"

struct LoadedDialogActor;

// What the settings scenes are opened with; AudioSettings reads the first two.
struct SettingsParams
{
    uint32_t buttonBarScene; // 0x00, the button bar scene
    const char* backLabel;   // 0x04, the B button's label key
    // Not the Xbox's, DisplaySettings: set to begin on the button that opens this page of options.
    int32_t startsOnButton = 0;
    GraphicsPage startPage = GraphicsPage::Options;
};

// The AudioSettings scene (scene 25, vtable 0x8214C300), 240 bytes on the Xbox: the speech, sfx and music sliders.
// A slider is picked with A, then moved; the speech one plays a line as it moves. Offsets are the Xbox's.
struct AudioSettings : UIScene
{
    AudioSettings(); // 0x8255DD28's construction
    int32_t ProcessMessage(XuiMessage* message) override; // 0x8255DDD0
    int32_t OnInit(const void* data) override;            // 0x8255DE80, data is the SettingsParams
    void OnDestroy() override;                                  // 0x8255DFF8
    int32_t OnPressing(void* source, int32_t unk, uint8_t user) override; // 0x826B9BC8

    uint8_t unkB1[0xF];
    void* speechVolumeSlider = nullptr; // 0xC0, "speechVolumeSlider"
    void* sfxVolumeSlider = nullptr;    // 0xC4, "sfxVolumeSlider"
    void* musicVolumeSlider = nullptr;  // 0xC8, "musicVolumeSlider"
    void* movingSlider = nullptr;       // 0xCC, the slider being moved
    int32_t unkD0 = 0;                  // 0xD0
    int32_t isMovingSlider = 0;         // 0xD4, set while a slider is being moved
    uint32_t buttonBarScene = 0xFFFFFFFFu; // 0xD8, the button bar scene
    const char* backLabel = nullptr; // 0xDC, the B button's label key
    LoadedDialogActor* speechSpeaker = nullptr; // 0xE0, the speaker whose line the speech slider plays
    void* speechCue = nullptr;       // 0xE4, that line's cue while it plays
    uint8_t unkE8[8];
};

// The "ControlSettings" list (vtable 0x8214C848), 36 bytes on the Xbox: the rumble and invert toggles.
struct ControlSettings : XuiClassList
{
    ~ControlSettings() override; // 0x82560528, its deleting form
    int32_t HandleMessage(XuiMessage* message) override;           // 0x825CD220
    int32_t FillItem(int32_t index, GameListItem* item) override; // 0x82560580
    int32_t GetItemCount() override;                                         // 0x82CC58A8

    int32_t itemCount = 0; // 0x1C, the item count
    int32_t playerSlot;    // 0x20, the player whose flags it shows, 255 for the first
};

// A button of the display settings that opens a page of the port's options. The scene it's in takes its press.
struct OptionsButton
{
    void* button = nullptr;
    void* icon = nullptr; // its icon's asset
};

// The "DisplaySettings" scene (scene 26, vtable 0x8214C9C8), 240 bytes on the Xbox: brightness, contrast and the
// options' buttons. Offsets are the Xbox's; display.h's DisplaySettings is the video mode's.
struct DisplaySettingsScene : UIScene
{
    DisplaySettingsScene(); // 0x825607F8's construction
    int32_t ProcessMessage(XuiMessage* message) override; // 0x825608A8
    int32_t OnInit(const void* data) override;            // 0x82560958, data is the SettingsParams
    void OnDestroy() override;                                  // 0x82560C28
    int32_t OnPressing(void* source, int32_t unk, uint8_t user) override; // 0x82560D38
    void* OnNavigate(void* target, void* from) override; // not the Xbox's, so that down from the brightness is the contrast

    uint8_t unkB1[0xF];
    void* brightnessSlider = nullptr; // 0xC0, "displayBrightnessSlider"
    void* contrastSlider = nullptr;   // 0xC4, "displayContrastSlider"
    void* movingSlider = nullptr;     // 0xC8, the slider being moved
    void* bigFontButton = nullptr;    // 0xCC, "useBigFontButton", hidden: the GAME SETTINGS page has its option
    void* tick = nullptr;             // 0xD0, "tick"
    void* tickBox = nullptr;          // 0xD4, "tickBox"
    void* aButton = nullptr;          // 0xD8, "aButton"
    int32_t isMovingSlider = 0;       // 0xDC, set while a slider is being moved
    uint32_t buttonBarScene = 0xFFFFFFFFu; // 0xE0, the button bar scene
    const char* backLabel = nullptr; // 0xE4, the B button's label key

    // Not the Xbox's, under the contrast.
    OptionsButton gameButton;
    OptionsButton graphicsButton;
};

// The FakePauseScreen scene (scene 80, vtable 0x8214CA68), 240 bytes on the Xbox: a caption looked up by its own text.
struct FakePauseScreen : UIScene
{
    FakePauseScreen(); // 0x82561018's construction
    int32_t OnInit(const void* data) override; // 0x82561108
    void OnDestroy() override;                       // 0x825610C8

    uint8_t unkB1[0xF];
    void* captionText = nullptr;  // 0xC0, "fakePauseCaption"
    LocTextReader frontendText{}; // 0xC4, "frontend_loctext"'s "frontend" section
    uint8_t unkE8[8];
};

extern void* g_audioSettingsClass;       // the AudioSettings class
extern void* g_audioSettingsBaseClass;   // the XuiScene class, with it
extern void* g_controlSettingsClass;     // the ControlSettings class
extern void* g_controlSettingsBaseClass; // the XuiList class, with it
extern void* g_displaySettingsClass;     // the DisplaySettings class
extern void* g_displaySettingsBaseClass; // the XuiScene class, with it
extern void* g_fakePauseScreenClass;     // the FakePauseScreen class
extern void* g_fakePauseScreenBaseClass; // the XuiScene class, with it

int32_t AudioSettings_CreateInstance(void* object, void** instance); // 0x8255DD28
// Starts or ends moving the focused slider, and puts the navigation back once it ends.
void AudioSettings_SetMovingSlider(AudioSettings* scene, int32_t editing); // 0x8255E078
void AudioSettings_UpdateButtonBar(AudioSettings* scene);                  // 0x8255E1B0, the button bar's labels
// Notify 11, a slider moved: the volume follows it and the first player keeps it.
int32_t AudioSettings_OnSliderMoved(AudioSettings* scene, void* source, const int32_t* data, int32_t* handled); // 0x8255E290

int32_t ControlSettings_CreateInstance(void* object, void** instance); // 0x825604A8
void ControlSettings_ToggleSelected(ControlSettings* list);                // 0x82560628, toggles the current item's flag
void ControlSettings_UpdateTick(ControlSettings* list, int32_t index);       // 0x825606F8, shows the item's tick for its flag

int32_t DisplaySettings_CreateInstance(void* object, void** instance); // 0x825607F8
void DisplaySettings_SetSliderEditing(DisplaySettingsScene* scene, int32_t editing); // 0x82560C58
void DisplaySettings_UpdateButtonPrompts(DisplaySettingsScene* scene);              // 0x82560DF8
// Port-only. Whether a press is for one of the options' buttons: its own, or that of the A button while it has the
// focus. Then page is the one to open.
bool DisplaySettings_IsOptionsPress(const DisplaySettingsScene* scene, const void* source, const void* aButton,
                                    GraphicsPage* page);
int32_t DisplaySettings_OnSliderChanged(DisplaySettingsScene* scene, void* source, const int32_t* data,
                                        int32_t* handled); // 0x82560EB0

int32_t FakePauseScreen_CreateInstance(void* object, void** instance); // 0x82561018
