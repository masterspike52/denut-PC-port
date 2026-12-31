#pragma once

#include <cstdint>

#include "game/app.h"
#include "game/ui.h"

// What a ProgressBox is opened with.
struct ProgressBoxParams
{
    const char16_t* title;       // 0x00, the title
    const char* cancelLabel;     // 0x04, the B button's label key
    MessageBoxCallback onCancel; // 0x08, called on cancel; false keeps the box open
    void* context;               // 0x0C, its context
};

// The ProgressBox scene (scene 99, vtable 0x82157940), 224 bytes on the Xbox: a title, a progress slider and a
// cancel button. Offsets are the Xbox's.
struct ProgressBox : UIScene
{
    ProgressBox();
    ~ProgressBox() override;                   // 0x82598E90, its deleting form
    int32_t OnInit(const void* data) override; // 0x82598EE8, data is the ProgressBoxParams
    void OnDestroy() override;                       // 0x82598FD8
    void Update(float frameTime) override;        // 0x82599030
    int32_t OnPressing(void* source, int32_t unk, uint8_t user) override; // 0x825990A8

    uint8_t unkB1[0xF];
    void* context = nullptr;               // 0xC0, the cancel callback's context
    MessageBoxCallback onCancel = nullptr; // 0xC4, the cancel callback
    void* titleText = nullptr;             // 0xC8, the "titleText"
    void* cancelButton = nullptr;          // 0xCC, the "buttonCancel"
    void* progressSlider = nullptr;        // 0xD0, the "progressSlider"
    uint32_t buttonBarScene = 0xFFFFFFFFu; // 0xD4, its button bar scene
    int32_t isCancelled = 0;               // 0xD8, set once cancelled; the next frame closes it
};

extern void* g_progressBoxClass;     // the ProgressBox class, looked up on first use
extern void* g_progressBoxBaseClass; // the XuiScene class, looked up with it

int32_t ProgressBox_CreateInstance(void* object, void** instance); // 0x82598E00
