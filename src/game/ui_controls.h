#pragma once

#include <cstddef>
#include <cstdint>

#include "core/asset_id.h"
#include "game/app.h"

struct XUIElementPropVal;

constexpr uint32_t kXuiPropBool = 1;
constexpr uint32_t kXuiPropString = 5;

// Message 2017's data, 28 bytes on the Xbox: the visual's image XUI wants, by its name or as a brush.
struct XuiImageData
{
    int32_t unk00;
    int32_t imageIndex;         // 0x04, the image's number
    int32_t unk08;
    void* unk0C;
    const char16_t* path; // 0x10, its XUI name
    void* brush;          // 0x14, or its brush
    int32_t unk18;
};

// Message 2015's data: the visual's text XUI wants.
struct XuiTextData
{
    int32_t unk00;
    int32_t textIndex;         // 0x04, the text's number
    int32_t unk08;
    const char16_t* text; // 0x0C, the text
};

constexpr int32_t kButtonKeyCount = 32;
constexpr int32_t kButtonFrameCount = 6;
constexpr int32_t kButtonImageCount = 3;

// A pad key of a button, 16 bytes on the Xbox.
struct ButtonKey
{
    int32_t state = 3;      // 0x00, its state: 1 pressed, 2 held, 3 up
    int32_t isReleased = 0; // 0x04, set once it's let go
    int32_t isTaken = 0;    // 0x08, set for a press something else took, which the scene isn't told of
    float pressTime = 0.0f; // 0x0C, how long it has been pressed
};

// The "XuiClass_Button_c" control on "XuiButton" (vtable 0x82120994), 604 bytes on the Xbox: plays its visual's
// "Rare_" frames as its pad key goes down and tells its scene. Offsets in comments are the Xbox's.
struct Button
{
    static void* operator new(size_t size) noexcept;
    static void operator delete(void* block);

    virtual int32_t ObjectProc(XuiMessage* message);    // UIScene's 0x823AF840, HandleMessage
    virtual int32_t HandleMessage(XuiMessage* message); // 0x823AF850
    virtual ~Button();                                  // 0x823AF9D0, its deleting form 0x823AF980

    void* object = nullptr; // 0x04, its XUI object
    ButtonKey keys[kButtonKeyCount];        // 0x08, by VkPad_ToButtonIndex
    uint32_t pressKey = 0;                  // 0x208, its "PressKey"
    int32_t unk20C = 0;                     // 0x20C
    int32_t canHold = 0;                    // 0x210, set for a press that can turn into a hold
    int32_t playsPress = 0;                 // 0x214, set while the press's frames play
    float holdDelay = 0.25f;                // 0x218, how long a press lasts, in seconds
    int32_t framesFound = 0;                // 0x21C, set once frames was looked up
    int32_t frames[kButtonFrameCount] = {}; // 0x220, its visual's named frames: press, hold and release, start and end
    int32_t unk238 = 0;                     // 0x238
    int32_t user = 255;                     // 0x23C, the user who pressed it
    int32_t playerSlot = 255;               // 0x240, its scene's player slot
    int32_t playerSlotRead = 0;             // 0x244, set once that was read
    const char16_t* imagePaths[kButtonImageCount] = {}; // 0x248, "ImagePath_1" to "ImagePath_3", XUI's copies
    int32_t acceptsAllInput = 0; // 0x254, "AcceptAllInput": any key presses it
    int32_t unfocusedInput = 0;  // 0x258, "UnfocusedInput": its key presses it without the focus
};

int32_t XuiClass_Button_c_CreateInstance(void* object, void** instance); // 0x823AEB90
const struct XuiPropDef* XuiClass_Button_c_GetPropDefs(uint32_t* count); // 0x823AEC78
int32_t UsesStr_AcceptAllInput(Button* button);                          // 0x823AFA40, reads its properties
int32_t Button_GetImagePath(uint32_t index, void* object, XUIElementPropVal* value);       // 0x823AFBD0
int32_t Button_SetImagePath(uint32_t index, void* object, const XUIElementPropVal* value); // 0x823AFC48
// Starts a press; whether the scene, or whatever took it before, took it.
bool XuiClass_Button_c_vf1_helper_823AFCC0(Button* button, uint32_t key, uint8_t user, int32_t taken); // 0x823AFCC0
void UsesStr_buttonA(Button* button);                                                      // 0x823AFE00
int32_t XuiClass_Button_c_vf1_helper_823AFEA8(Button* button, XuiMessage* message, int32_t* handled); // 0x823AFEA8
int32_t XuiClass_Button_c_vf1_helper_823AFFE0(Button* button, XuiMessage* message, int32_t* handled); // 0x823AFFE0
int32_t XuiClass_Button_c_vf1_helper_823B0110(Button* button, XuiMessage* message, int32_t* handled); // 0x823B0110
void XuiClass_Button_c_vf1_helper_823B0498(Button* button, ButtonKey* key, int32_t index, int32_t force); // 0x823B0498
int32_t XuiClass_Button_c_vf1_helper_823B0590(Button* button, XuiMessage* message);        // 0x823B0590
UIScene* XuiElement_GetOwnerScene(const Button* button);                                   // 0x823B0090
bool XuiClass_shared_823B0898(Button* button, int32_t start, int32_t end, int32_t loop);   // 0x823B0898
// The key's place in a button's keys, or -1: the 0x5800, 0x5810, 0x5820 and 0x5830 keys, eight of each.
int32_t VkPad_ToButtonIndex(uint32_t key);     // 0x823B0640
uint32_t VkPad_FromButtonIndex(int32_t index); // 0x823B0770
extern Button* g_pressedButton;                // the button being pressed

// An image of a slider: an asset's texture.
struct SliderImage
{
    void* asset;         // 0x00, the asset's data
    uint8_t unk04[4];
    AssetId assetId;          // 0x08, the asset
    char16_t textureName[32]; // 0x0C, the texture's XUI name
    int32_t isLoaded;         // 0x4C, set once it's loaded
    int32_t loadCount;        // 0x50, how many times it was loaded
    int32_t unk54;            // 0x54
};

// A text and image of a slider, 260 bytes on the Xbox.
struct SliderColumn
{
    char16_t text[128] = {};      // 0x00
    SliderImage* image = nullptr; // 0x100, Mem_Alloc'd
};

// The "XuiClass_Slider_c" control on "XuiControl" (vtable 0x82120AB4), 788 bytes on the Xbox: a slider's texts and
// images. The Xbox leaves the columns unset.
struct Slider
{
    static void* operator new(size_t size) noexcept;
    static void operator delete(void* block);

    virtual int32_t ObjectProc(XuiMessage* message);    // UIScene's 0x823AF840, HandleMessage
    virtual int32_t HandleMessage(XuiMessage* message); // 0x823B3BC8
    virtual ~Slider();                                  // 0x823B3CA8, its deleting form 0x823B3C58

    void* object = nullptr;  // 0x04, its XUI object
    SliderColumn columns[3]; // 0x08
};
int32_t XuiClass_Slider_c_CreateInstance(void* object, void** instance); // 0x823AF158
int32_t XuiClass_Slider_c_LoadImages(Slider* slider);                    // 0x823B3D40

// The "XuiClass_MessageBox" scene (scene 105, vtable 0x82120A58), 192 bytes on the Xbox.
struct XuiClassMessageBox : UIScene
{
    XuiClassMessageBox() : UIScene(105) {}
    int32_t OnInit(const void* data) override; // 0x823B3B80
    void vf5() override;                       // 0x823B3BB0
};
int32_t XuiClass_MessageBox_CreateInstance(void* object, void** instance); // 0x823AEF48
int32_t XuiClass_Scene_CreateInstance(void* object, void** instance);      // 0x823AEED0
int32_t XuiClassList_c_CreateInstance(void* object, void** instance);      // 0x823AF058

// Registers the game's XUI controls and looks each class up.
void XuiClass_Button_c_RegisterClasses(); // 0x823AF360
extern void* g_messageBoxControlClass;     // the XuiClass_MessageBox class
extern void* g_messageBoxControlBaseClass; // the XuiScene class, with it
extern void* g_sliderClass;                // the XuiClass_Slider_c class
extern void* g_sliderBaseClass;            // the XuiControl class, with it
