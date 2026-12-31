#pragma once

#include <cstdint>

#include "game/app.h"

struct Entity;

// What MPPlayerText::OnInit copies from App_OpenScene's third argument to params; 12 bytes on the Xbox.
struct MPPlayerTextParams
{
    Entity* entity;       // 0x00, the entity PlayerSights_UpdateNameTags opens it for
    uint32_t slot;        // 0x04, the player slot
    Entity* replayEntity; // 0x08, the entity a replay's score display opens it for
};

// The scene of class MPPlayerText_c (scene 23, vtable 0x8215E6F0), 288 bytes on the Xbox: a player's name tag over
// their entity. Offsets are the Xbox's.
struct MPPlayerText : UIScene
{
    MPPlayerText() : UIScene(23) {}
    int32_t OnInit(const void* data) override; // 0x825C8CE0, data is an MPPlayerTextParams
    void OnDestroy() override;                       // 0x825C8E80
    void Update(float frameTime) override;        // 0x825C9100
    void* SaveState() override;                     // UIScene_SaveSceneIndex

    uint8_t unkB1[0xF];
    void* tag = nullptr;         // 0xC0, the "tag", sized to fit the name
    void* arrow = nullptr;       // 0xC4, its "arrow"
    void* arrowFill = nullptr;   // 0xC8, the "arrowFill", filled with the colour at half brightness
    void* arrowBorder = nullptr; // 0xCC, the "arrowBorder"
    void* icon = nullptr;        // 0xD0, the voice "icon", hidden in state 3
    void* iconTalking = nullptr; // 0xD4, "iconTalking", shown in voice state 0
    void* iconQuiet = nullptr;   // 0xD8, "iconQuiet", shown in voice state 1
    void* iconMuted = nullptr;   // 0xDC, "iconMuted", shown in voice state 2
    void* iconBorder = nullptr;  // 0xE0, "iconBorder"
    void* iconFill = nullptr;    // 0xE4, "iconFill", filled with a radial gradient into the colour
    void* playerName = nullptr;  // 0xE8, the "playerName" text element
    void* border = nullptr;      // 0xEC, the "border"
    void* fillLeft = nullptr;    // 0xF0, "fillLeft", filled with the colour
    void* fillCentre = nullptr;  // 0xF4, "fillCentre", filled like iconFill
    void* fillRight = nullptr;   // 0xF8, "fillRight", filled like fillLeft
    MPPlayerTextParams params; // 0xFC
    int32_t voiceState = 3;    // 0x108, the voice state the icons show
    float halfWidth;  // 0x10C, half the root's width
    float halfHeight; // 0x110, half its height
    uint32_t lastColour = 255; // 0x114, the colour last applied
    float viewportLeft = 0.0f; // 0x118, the viewport's left edge
    float viewportTop = 0.0f;  // 0x11C, and top
};

void MPPlayerText_SetNameAndColour(MPPlayerText* scene, const char* name, uint32_t colour); // 0x825C94C8
int32_t MPPlayerText_c_CreateInstance(void* object, void** instance); // 0x825C8A88
// Fits the scene to its player's viewport; without a camera for it, a 1 by 1 box at the corner.
void MPPlayerText_FitToViewport(MPPlayerText* scene); // 0x825C8BB0
// Projects the point by the current camera into the viewport; false behind the eye. On screen means within 1.4 of
// the centre in the projected units.
bool MPPlayerText_ProjectPoint(const Vec4* point, float* screen, int32_t* onScreen); // 0x825C8E90
