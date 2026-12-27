#pragma once

#include <cstdint>

// XUI, the Xbox's user interface library: what the game calls of it, not decompiled code. Objects are handles.

struct AssetManagerProtocol;
struct D3DDevice;
struct D3DPresentParameters;
struct D3DTexture;
struct IngameView;
struct Matrix44;
struct Vec4;
struct XUIElementPropVal;
struct XuiKeystrokeMessage;
struct XuiMessage;
struct XuiNotifyData;
struct XuiSetTextData;
struct XuiTextureInfo;
struct XuiTypeface;
namespace platform
{
struct Keystroke;
}

// The library itself, its visuals and its resources.
struct XuiInitParams // XUIInitParams
{
    uint32_t size;
    uint32_t flags;
    uint32_t hooks;
};
int32_t XuiInit(const XuiInitParams* params);                                           // 0x82A22FD8
int32_t XuiFreeVisuals(const char16_t* prefix);                                         // 0x82A2A5D8
int32_t XuiLoadVisualFromBinary(const char16_t* path, const char16_t* prefix);          // 0x82A2A728
int32_t XuiResourceRegisterProtocol(AssetManagerProtocol* protocol, void* oldProtocol); // 0x82A2BC70
int32_t Display_ApplyPendingMode_helper(const char16_t* protocol);                      // 0x82A2BB80; given u"assetMan"
int32_t XuiResourceLoadAllNoLoc(const char16_t* path, void** data, uint32_t* size);     // 0x82A2BB20
int32_t XuiRegisterTypeface(const XuiTypeface* typeface, int32_t isDefault);            // 0x82A239A8
int32_t XuiUnregisterTypeface(const char16_t* name);                                    // 0x82A237E0
int32_t j_XuiVideo_Register();                                                          // 0x82A67AC8
int32_t XuiVideo_Unregister();                                                          // 0x82A67048
int32_t XuiHtmlRegister();                                                              // 0x82A0E5F0
int32_t XuiHtmlControl_UnregisterClasses();                                             // 0x82A079D0
int32_t XuiFreeResources(void* resources, uint32_t resourceBits);                       // 0x82A271E8
void XuiFree(void* block);                                                              // 0x82A23B68

// Its renderer.
using XuiTextureLoader = int32_t (*)(void* device, const char16_t* name, XuiTextureInfo* info, D3DTexture** texture);
int32_t XuiRenderInitShared(D3DDevice* device, const D3DPresentParameters* parameters,
                            XuiTextureLoader loader); // 0x82A549A8
int32_t XuiRenderUninitShared();                      // 0x82A52D10
// The port's: the view puts a canvas of that many pixels in the middle of a wider picture, and shapes that go from side
// to side of it are drawn across the whole picture. A width of 0 ends this.
void XuiRender_SetCanvas(void* dc, const Matrix44& view, float width);
int32_t XuiRenderCreateDC(void** dc);                 // 0x82A52E60
void XuiRenderDestroyDC(void* dc);                    // 0x82A52F10
int32_t XuiDC_GetD3DDevice(void* dc, D3DDevice** device); // 0x82A52FE8, adds a reference to the device
int32_t CXuiModule_util(void* object);                    // 0x82A52DD0

// Its texture object, as XuiD3DTexture_Create makes.
struct XuiD3DTexture
{
    virtual uint32_t AddRef() = 0;
    virtual uint32_t Release() = 0;
    virtual D3DTexture* GetBaseTexture() = 0;
};
int32_t XuiD3DTexture_Create(void* device, D3DTexture* texture, void** out); // 0x82A54F70
// 0x82A54BF8. A width and height stand in for the texture's own size where the brush is placed.
int32_t XuiTexture_CreateFromD3DTexture(D3DTexture* texture, void** brush, uint32_t width = 0, uint32_t height = 0);
void XuiBrush_Delete(void* brush);                                           // 0x82A53120
void Common_util_82A53258(void* texture, int32_t freeIfUnused);              // 0x82A53258, releases a texture
// Makes the D3D texture known to XUI by the name.
int32_t StatusDial_util(const char16_t* name, D3DTexture* texture, const XuiTextureInfo* info,
                        void** handle); // 0x82A54E68
using XuiCustomGlyphCallback = int32_t (*)(void* unk, char16_t glyph, int32_t unk2, uint16_t* width,
                                           uint16_t* height, uint16_t* unk3, void** texture, float* uv);
int32_t XuiFontSetCustomGlyph(char16_t glyph, XuiCustomGlyphCallback callback, void* device); // 0x82A4E3B8

// XUIClass, what XuiRegisterClass takes: 40 bytes on the Xbox, zeroed before it's filled.
struct XuiClassInfo
{
    uint32_t unk00;
    const char16_t* name;     // 0x04, the class's name
    const char16_t* baseName; // 0x08, its base class's name
    uint32_t unk0C;
    int32_t (*objectProc)(void* object, XuiMessage* message, void* instance); // 0x10, hands an instance its messages
    int32_t (*create)(void* object, void** instance);                         // 0x14, creates an instance
    int32_t (*destroy)(void* instance);                                       // 0x18, deletes one
    const void* properties; // 0x1C, its property definitions
    uint32_t propertyCount; // 0x20, their count
    uint32_t unk24;
};
// XUIElementPropDef, 48 bytes on the Xbox. Without a getter and setter XUI uses the place in the instance itself.
struct XuiPropDef
{
    uint32_t flags;              // 0x00
    uint32_t id;                 // 0x04, its id once registered on the Xbox; unused here
    uint32_t offset;             // 0x08, its offset in the instance
    uint32_t bit;                // 0x0C, a bool's bits there, or 0 for a whole word
    const char16_t* name;        // 0x10, its name
    uint32_t type;               // 0x14, its type: 1 a bool, 5 a string
    const void* defaultValue;    // 0x18, its default
    const void* customFunctions; // 0x1C, a custom property's functions
    int32_t (*getter)(uint32_t index, void* object, XUIElementPropVal* value);       // 0x20, the getter
    int32_t (*setter)(uint32_t index, void* object, const XUIElementPropVal* value); // 0x24, the setter
    const XuiPropDef* (*getDefinitions)(uint32_t* count);    // 0x28, an object property's own definitions
    int32_t (*getValueCount)(void* object, uint32_t* count); // 0x2C, how many values an indexed one has
};
int32_t XuiRegisterClass(const XuiClassInfo* info, void** handle); // 0x82A1F350
int32_t XuiUnregisterClass(const char16_t* name);                  // 0x82A1F5C8
void* XuiFindClass(const char16_t* name);                          // 0x822023C0
bool XuiClassDerivesFrom(void* objectClass, void* baseClass);      // 0x82228F48
const void* XuiDefault_EmptyString();                              // 0x82A1BCC0
const void* XuiDefault_False();                                    // 0x82A1BD30

// Objects and their instances.
int32_t XuiCreateObject(const char16_t* className, void** object);            // 0x82A1F6B8
void XuiDestroyObject(void* object);                                          // 0x82A1F728
bool XuiHandleIsValid(void* object);                                          // 0x82229048
void* XuiGetObjectClass(void* object);                                        // 0x82229010
int32_t XuiGetBaseObject(void* object, void** base);                          // 0x8223B6E8
void* XuiGetOuter(void* object);                                              // 0x82229AD0
int32_t XuiCpp_InstanceFromHandle(void* object, void** instance);             // 0x82229BE8
void* XuiObject_XuiGetInstance(void* object, void* objectClass);              // 0x82A07970
IngameView* XuiIngameContainer_FromHandle(void* object);                      // 0x82228960
int32_t XuiCpp_ObjectProc(void* object, XuiMessage* message, void* instance); // 0x82229F50
int32_t XuiCppScene_DestroyInstance(void* instance);                          // 0x825B9C48, deletes it
int32_t XuiCppList_DestroyInstance(void* instance);                           // 0x825B9D38, likewise
int32_t XuiCppControl_DestroyInstance(void* instance);                        // 0x825D1148, likewise
int32_t Game_util_821CB380(void* object, uint32_t unk);                       // 0x821CB380, the object's vf17
int32_t ComObject_CallVf23(void* object, const Matrix44* matrix);             // 0x821D55E8
int32_t ComObject_CallVf24(void* object, Matrix44* matrix);                   // 0x8225CD60

// Their properties; object properties hold their object at pointer.
struct XUIElementPropVal
{
    uint32_t type;       // 0x00
    void* pointer;       // 0x04
    uint8_t bytes[0x18]; // 0x08
};
void XUIElementPropVal_Init(XUIElementPropVal* value);                            // 0x821CB250
void XUIElementPropVal_Clear(XUIElementPropVal* value);                           // 0x8225CD88 (a thunk)
void XUIElementPropVal_SetString(XUIElementPropVal* value, const char16_t* text); // 0x82A23DD0
void XUIElementPropVal_SetUint(XUIElementPropVal* value, uint32_t number);        // 0x82A23CF8
void XUIElementPropVal_SetFloat(XUIElementPropVal* value, float number);          // 0x821B8120
void XUIElementPropVal_SetVector(XUIElementPropVal* value, const float* vector);  // 0x8226FEF8, three floats
void XUIElementPropVal_SetColorARGB(XUIElementPropVal* value, uint8_t alpha, uint8_t red, uint8_t green,
                                    uint8_t blue); // 0x82A23D88
int32_t XuiObjectGetPropertyId(void* object, const char16_t* name, uint32_t* id); // 0x821CB260
int32_t XuiObjectGetProperty(void* object, uint32_t id, uint32_t index, XUIElementPropVal* value); // 0x82270150
int32_t XuiObjectSetProperty(void* object, uint32_t id, uint32_t index, const XUIElementPropVal* value); // 0x82A18700
// A property object's vtable slots 1, 4 and 5.
int32_t XuiPropObject_GetPropertyId(void* object, const char16_t* name, uint32_t* id);
int32_t XuiPropObject_GetProperty(void* object, uint32_t id, uint32_t index, XUIElementPropVal* value);
int32_t XuiPropObject_SetProperty(void* object, uint32_t id, uint32_t index, const XUIElementPropVal* value);

// Messages.
void XuiObject_XuiMessage_82A661E0(XuiMessage* message, uint32_t id);             // 0x82A661E0
void XuiObject_XuiMessageSetData(XuiMessage* message, void* data, uint32_t size); // 0x823B14E8
int32_t XuiSendMessage(void* object, XuiMessage* message);                        // 0x82229DB0
int32_t XuiBroadcastMessage(void* object, XuiMessage* message);                   // 0x82A1F818
void XuiMsgInit_FromKeystroke(XuiKeystrokeMessage* message, const platform::Keystroke* keystroke, void* focus,
                              uint32_t isWorldStopped);             // 0x823B5CD8
int32_t Common_util_82A26C68(const platform::Keystroke* keystroke); // 0x82A26C68
// Makes the message notify 14 of kind 6 from the source, with the notify as its data.
void XuiMsgInit_XM_NOTIFY(XuiMessage* message, XuiNotifyData* notify, void* source); // 0x825D2F28
void memset_wrapper_825D2F80(XuiNotifyData* notify, void* data); // 0x825D2F80, zeroes 8 bytes of data for it

// Timers and timelines.
int32_t XuiSetTimer(void* object, uint32_t id, uint32_t milliseconds); // 0x82A2D1E0
int32_t XuiKillTimer(void* object, uint32_t id);                       // 0x82A2D2A8
void XuiTimersRun();                                                   // 0x821D1798
void XuiTimelines_Advance(float milliseconds);                         // 0x8222B530
struct XuiNamedFrame // a named frame of a timeline, 16 bytes on the Xbox
{
    const char16_t* name; // 0x00, its name
    int32_t frame;        // 0x04, its frame
    uint32_t action;      // 0x08, what happens there: 0 nothing, 1 stops, 2 plays from target, 3 stops there
    int32_t target;       // 0x0C, the named frame it goes to, or negative
};
struct XuiTimeline // only the fields the game reads
{
    uint8_t unk00[0x24];
    XuiNamedFrame* namedFrames; // 0x24, its named frames
    uint8_t unk28[0xC];
    int32_t length;        // 0x34, its length in frames, as the shared getter 0x82A6DD90 reads it
    uint8_t unk38[8];
    int32_t reachedFrame;        // 0x40, the named frame last reached, or negative
};
int32_t Common_util_821CC990(void* element, XuiTimeline** timeline); // 0x821CC990, the element's timeline
int32_t XuiTimeline_Play(XuiTimeline* timeline, int32_t start, int32_t initial, int32_t end, int32_t loop,
                         int32_t recurse); // 0x8222A2A0
int32_t XuiElementPlayTimeline(void* element, int32_t start, int32_t initial, int32_t end, int32_t loop,
                               int32_t recurse);                                      // 0x82A25568
int32_t XuiElementFindNamedFrame(void* element, const char16_t* name, int32_t* frame); // 0x82A255C8

// Elements: the tree, places, looks and focus.
int32_t XuiElementGetParent(void* element, void** parent);                         // 0x82229C90
int32_t XuiElementGetFirstChild(void* object, void** child);                       // 0x8222D2D0
int32_t XuiElementGetLastChild(void* object, void** child);                        // 0x822335D8
int32_t XuiElementGetNext(void* object, void** next);                              // 0x82229110
void XuiElementGetChildById(void* element, const char16_t* id, void** child);      // 0x82247F88
void XuiElementAddChild(void* parent, void* child);                                // 0x82A24F68
int32_t XuiElementIsDescendant_thunk(void* object, void* descendant);              // 0x82270258
int32_t XuiObject_XuiGetInstance_wrapper_82242A68(void* element, const char16_t** id); // 0x82242A68, its id
int32_t XuiElementGetBounds(void* element, float* width, float* height);           // 0x82A66278
int32_t XuiSend_XM_GET_BOUNDS(void* element, float* width, float* height);         // 0x825AB210
int32_t XuiElementSetBounds(void* element, float width, float height);             // 0x82A27180
int32_t XuiElementGetPosition(void* object, Vec4* position);                       // 0x8223D020
int32_t XuiElement_SetPositionFromHandle(void* element, const Vec4* position);     // 0x82235C88
int32_t XuiElement_SetRotationFromHandle(void* element, const Vec4* rotation);     // 0x821E0AF0
int32_t XuiElementSetScale(void* element, const float* scale);                     // 0x82A25168, three floats
int32_t MultiPlayerCollectPoints_util(void* element, float* scale);                // 0x82A25118, the element's scale
bool XuiElementIsShown(void* object);                                              // 0x822850F0
int32_t XuiElementIsShown_82A25F30(void* element);                                 // 0x82A25F30
void XuiElementSetShow(void* element, int32_t show);                               // 0x824FC1B8
void Common_util_821E81A0(void* element, float opacity);          // 0x821E81A0, the instance's float setter
int32_t BanjoHealthIndicator_util(void* element, float* opacity); // 0x821ED5B8, that float's getter
void* XuiElementGetUserFocus(uint8_t user);                                        // 0x82263290
int32_t j_XuiElementSetUserFocus(void* object, uint8_t user);                      // 0x82A28368, 0 on success
bool XuiElementHasFocus(void* element);                                            // 0x82A247B8
uint8_t XuiElementGetFocusUser(void* element);                                     // 0x82A24830
void XuiElement_SetNavUpDown(void* element, const char16_t* up, const char16_t* down); // 0x8254B0F0, "NavUp" and "NavDown"
int32_t XuiVisual_Create_thunk(const char16_t* name, const char16_t* prefix, void** visual); // 0x82A29788

// Texts, images and figures. A gradient stop is a colour and its position along the fill.
void Common_util_82A25780(void* element, const char16_t* text);            // 0x82A25780, XuiTextElementSetText's body
const char16_t* Common_util_82A257D0(void* element);                       // 0x82A257D0, a text element's text
void Class82004560_util(void* element, const char16_t* text, float* rect); // 0x82A27378, the text's extent
int32_t Class82155C60_util_82A256B0(void* image, const char16_t* path);    // 0x82A256B0, sets an image's path
void Common_util_82A25808(void* element, const char16_t* path);            // 0x82A25808, likewise
struct XuiGradientStop
{
    uint32_t colour;
    float position;
};
void ReplaySaving_util_82A27270(void* element, int32_t type, uint32_t colour, const XuiGradientStop* stops,
                                int32_t count, float angle, const float* scale,
                                const float* offset); // 0x82A27270, sets a figure's fill

// Controls.
int32_t XuiControlSetText(void* control, const char16_t* text);        // 0x823B3F10
int32_t XuiControlSetText_Inline(void* control, const char16_t* text); // 0x825B0058, to the control's outer
void XuiMessage_InitSetText(XuiMessage* message, XuiSetTextData* data, const char16_t* text); // 0x8254B1A8, XM 2016
const char16_t* XuiSend_XM_CONTROL_GET_TEXT(void* control);            // 0x82566030
const char16_t* XuiSendOuter_XM_2015(void* control);                   // 0x825D0F88, its outer object's text
int32_t XuiControlIsEnabled(void* control);                            // 0x825D0FD0
void XuiSend_XM_CONTROL_SET_ENABLE(void* control, int32_t enable);     // 0x823B26F0
int32_t XuiControlGetVisual(void* control, void** visual);             // 0x821EF288
int32_t XuiControl_HasUnfocusedInput(void* control);                   // 0x82A24A60
void* XuiControl_FindNavigation(void* control, uint32_t direction, int32_t onlyEnabled, int32_t onlyShown); // 0x82A26FE0
int32_t XuiSend_XM_2000(void* control);                                // 0x82A2FEB0, message 2000's value
int32_t XuiSend_XM_2001(void* control);                                // 0x825D1018, message 2001 with 1
int32_t XuiSend_XM_2001_82A2FEF8(void* control, int32_t value);        // 0x82A2FEF8, message 2001 with the value
int32_t XuiControl_XuiMessage(void* control, int32_t value);           // 0x82A2FD50, message 2003 with the value
int32_t AudioSettings_util_82A25868(void* slider, int32_t value);      // 0x82A25868, XuiSliderSetValue
void* XuiComboBox_util();                                              // 0x82259E08, returns dword_82DAA740
int32_t CommonSharedVideo_vf4_helper(void* video, void* player);       // 0x82A66B70, XuiVideoSetPlayer

// Lists.
struct XuiCurrentItemData // message 2007's data, 8 bytes on the Xbox: the current item and its control
{
    int32_t index; // 0x00
    void* control; // 0x04
};
void XuiMsgInit_XM_2007_825D0EF0(XuiMessage* message, XuiCurrentItemData* data);            // 0x825D0EF0
int32_t XuiSend_XM_2007(void* list);                                                        // 0x8255E5B0, the current item or -1
void* XuiSend_XM_2009(void* list, int32_t index);                                           // 0x82A2FBA0, the item's control, or nullptr
void XuiMsgInit_XM_2012_82A2F3E0(XuiMessage* message, int32_t* data, int32_t kind);         // 0x82A2F3E0, data[1] the count
uint32_t XuiSend_XM_2012(void* list);                                                       // 0x82563C68, message 2012's kind 3 count
uint32_t XuiSend_XM_2012_82A2FBE8(void* list);                                              // 0x82A2FBE8, the items in view
void XuiMsgInit_XM_2014(XuiMessage* message, uint32_t* data, int32_t index, int32_t count); // 0x82A2F4C0, delete items
int32_t XuiSend_XM_2024(void* list, int32_t index);                                         // 0x82A2FF88, whether the item's enabled
int32_t XuiCommonList_util(void* list, int32_t index, int32_t count);                       // 0x823B1710, inserts items
bool XuiList_IsItemVisible(void* list, int32_t index);                                      // 0x82570D98
int32_t XuiList_util(void* list, int32_t index);                                            // 0x823B16C8, scrolls to the item
int32_t XuiList_util_82A30148(void* list, int32_t index);                                   // 0x82A30148, whether it's in view

// Html controls. Of what GetInfo gives only the count is read.
struct XuiHtmlInfo
{
    uint8_t scrollState[0x10]; // 0x00
    int32_t maxScroll;         // 0x10, how far down the text can be scrolled
    uint8_t unk14[4];
};
int32_t XuiHtmlControl_GetInfo(void* control, XuiHtmlInfo* info);    // 0x82A07A88
int32_t XuiHtmlControl_SetLineHeight(void* control, int32_t height); // 0x82A07A38

// Scenes and tab scenes.
int32_t XuiSceneCreate(const char16_t* basePath, const char16_t* scenePath, void* initData, void** scene); // 0x82A29778
int32_t XuiSceneSetBackScene(void* scene, uint32_t index, uint32_t backScene); // 0x82A25718
void XuiSceneNavigateFirst(void* parent, void* scene, uint8_t slot);           // 0x82A29B10
int32_t XuiScene_NavigateForward(void* scene, int32_t stayVisible, void* forward, uint8_t user); // 0x82A29C50
int32_t XuiScene_NavigateBackTo(void* scene, void* back, uint8_t user);        // 0x82A29E40, an HRESULT
int32_t XuiScene_PlayTransBackFrom(void* object);                              // 0x82A29790, an HRESULT
void* XuiSceneNavigate_ExchangeUnknown20(void* scene, void* back);             // 0x82A26050, the old one
void* XuiSceneNavigate_GetUnknown20(void* scene);                              // 0x82A302B8
void App_util_82A27098(void* object);                                          // 0x82A27098
extern void* g_xuiTabSceneClass; // 0x82DA8FD0, the XuiTabScene class, which XuiTabScene_Register sets
// Port-only: the tab count at 0x08 of the XDK's tab scene instance, which UIScene_XuiGetInstance reads inline.
uint32_t XuiTabScene_TabCount(void* instance);
