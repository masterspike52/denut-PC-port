#pragma once

#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

#include "core/math.h"
#include "game/app.h"
#include "xui/render.h"

// XUI's core: classes, objects, messages, properties and the element tree. Offsets in comments are the Xbox's.

// The core's results; the others are in render.h.
constexpr int32_t kXuiErrorType = static_cast<int32_t>(0x80300001u);          // a value of the wrong kind
constexpr int32_t kXuiErrorNoCount = static_cast<int32_t>(0x80300002u);       // an indexed property without a count
constexpr int32_t kXuiErrorNoClass = static_cast<int32_t>(0x80300004u);
constexpr int32_t kXuiErrorClassExists = static_cast<int32_t>(0x80300005u);
constexpr int32_t kXuiErrorNoBaseClass = static_cast<int32_t>(0x80300006u);
constexpr int32_t kXuiErrorNoProperty = static_cast<int32_t>(0x80300007u);
constexpr int32_t kXuiErrorPropertyType = static_cast<int32_t>(0x80300008u);
constexpr int32_t kXuiErrorPropertyId = static_cast<int32_t>(0x80300009u);
constexpr int32_t kXuiErrorNoObject = static_cast<int32_t>(0x8030000Au);
constexpr int32_t kXuiErrorPropertyIndex = static_cast<int32_t>(0x8030000Cu);
constexpr int32_t kXuiErrorBadFile = static_cast<int32_t>(0x8030000Du);
constexpr int32_t kXuiErrorNoElement = static_cast<int32_t>(0x80300016u);     // not an object of the class asked for
constexpr int32_t kXuiErrorBadPackage = static_cast<int32_t>(0x8030001Cu);
constexpr int32_t kXuiErrorClassInUse = static_cast<int32_t>(0x80300024u);

// The core's messages; the controls' start at 2000, in controls.h.
constexpr uint32_t kXmRender = 0;              // XuiRenderData
constexpr uint32_t kXmPreRender = 1;           // XuiRenderData
constexpr uint32_t kXmHitTest = 3;             // XuiHitTestData
constexpr uint32_t kXmChildAdded = 4;          // void*, the child
constexpr uint32_t kXmParentChanged = 5;       // XuiParentChangedData
constexpr uint32_t kXmGetBounds = 6;           // float[2]
constexpr uint32_t kXmParentSize = 8;                   // XuiSizeData, to the first child once its parent has a new size
constexpr uint32_t kXmSkinChanged = 9;
constexpr uint32_t kXmDestroy = 10;
constexpr uint32_t kXmWantFocus = 11;          // int32_t
constexpr uint32_t kXmSetFocus = 12;           // XuiFocusData, otherElement the one that had it
constexpr uint32_t kXmKillFocus = 13;          // XuiFocusData, otherElement the one that gets it
constexpr uint32_t kXmNotify = 14;             // XuiNotifyData
constexpr uint32_t kXmTimelineEnd = 15;        // void*, the element
constexpr uint32_t kXmSize = 16;               // XuiSizeData, as the element itself gets a new size
constexpr uint32_t kXmGetShowState = 17;       // int32_t
constexpr uint32_t kXmSetShowState = 18;       // int32_t
constexpr uint32_t kXmInit = 19;               // void*, the scene's init data
constexpr uint32_t kXmGetBasePath = 24;        // const char16_t*
constexpr uint32_t kXmSetBasePath = 25;        // const char16_t*
constexpr uint32_t kXmNavigateReturn = 26;                 // void*, the scene left, to the one that's gone back to
constexpr uint32_t kXmGetBackScene = 27;       // void*
constexpr uint32_t kXmSetBackScene = 28;       // void*[2], the new one and the old one
constexpr uint32_t kXmTransitionStart = 29;    // XuiTransitionData
constexpr uint32_t kXmTransitionEnd = 30;      // XuiTransitionData
constexpr uint32_t kXmChildRemoved = 32;       // void*, the child
constexpr uint32_t kXmChildSaving = 33;                 // XuiChildSavingData
constexpr uint32_t kXmGetVisualPrefix = 34;    // const char16_t*
constexpr uint32_t kXmSetVisualPrefix = 35;    // const char16_t*
constexpr uint32_t kXmKeyDown = 36;            // XuiKeyData
constexpr uint32_t kXmKeyUp = 37;              // XuiKeyData
constexpr uint32_t kXmChar = 38;               // XuiCharData
constexpr uint32_t kXmTimer = 39;              // uint32_t, the timer's id
constexpr uint32_t kXmDiscardResources = 40;   // uint32_t, bits: 1 drawing, 4 fonts
constexpr uint32_t kXmInitResources = 41;
constexpr uint32_t kXmSkipTransition = 42;                 // ends a scene's transition at once
constexpr uint32_t kXmNavigateForward = 43;                 // void*, the scene it goes to, which the current one may change or clear
constexpr uint32_t kXmGetResourcesToFree = 47;                 // uint32_t, what XuiFreeResources frees once a scene has left
constexpr uint32_t kXmGetFocusRecursionDisabled = 2054;             // int32_t, whether an element keeps the focus from those in it
constexpr uint32_t kXmSetFocusRecursionDisabled = 2055;             // int32_t, changes it

struct XuiHitTestData
{
    int32_t x;        // 0x00, x
    int32_t y;        // 0x04, y
    int32_t isInside; // 0x08, set when it's inside
};

struct XuiParentChangedData
{
    int32_t hasParent; // 0x00, set when it got a parent
    void* oldParent;   // 0x04, the parent it had
    void* newParent;   // 0x08, the parent it has now
};

struct XuiSizeData
{
    float oldWidth;  // 0x00, the old width
    float oldHeight; // 0x04, the old height
    float newWidth;  // 0x08, the new width
    float newHeight; // 0x0C, the new height
};

struct XuiFocusData
{
    void* otherElement; // 0x00
    uint8_t user;       // 0x04, the user
};

struct XuiChildSavingData
{
    void* child;    // 0x00, the child
    int32_t answer; // 0x04, the answer
};

struct XuiKeyData // what XuiInput_SendKeystroke makes of a pad's or keyboard's key
{
    uint32_t key;       // 0x00, the virtual key
    uint16_t character; // 0x04, its character
    uint32_t flags;     // 0x08, the keystroke's flags
    uint8_t user;       // 0x0C, the user
};

struct XuiCharData
{
    uint16_t character; // 0x00
    uint32_t flags;     // 0x04, the keystroke's flags
    uint8_t user;       // 0x08, the user
};

// Memory. Strings XUI keeps are XuiAlloc'd copies, freed with XuiFree.
void* XuiAlloc(size_t size); // 0x82A23B40, null when there's none left
// Replaces a kept string with a copy of the text; a null text leaves it null.
int32_t XuiClass_XuiCopyString(char16_t** string, const char16_t* text); // 0x82A15590

// Classes. A built-in class is registered like the game's own, with an XuiClassInfo.
// XuiFindClass, XuiGetObjectClass and the class globals give an XuiClassRecord* as a void*.
struct XuiClassRecord
{
    std::u16string name;     // 0x04, its name
    std::u16string baseName; // 0x08, its base class's
    int32_t (*objectProc)(void* object, XuiMessage* message, void* instance); // 0x10
    int32_t (*create)(void* object, void** instance);                         // 0x14
    int32_t (*destroy)(void* instance);                                       // 0x18
    const XuiPropDef* properties; // 0x1C, its properties
    uint32_t propertyCount;       // 0x20, their count
    XuiClassRecord* base;         // 0x28, its base class
    uint32_t firstPropertyId;     // 0x2C, its first property's id
    uint32_t useCount;            // 0x34, the objects and classes that use it
};
// Registers a class and sets its global to its handle.
int32_t XuiClass_Register(const char16_t* name, const char16_t* base,
                          int32_t (*proc)(void* object, XuiMessage* message, void* instance),
                          int32_t (*create)(void* object, void** instance), int32_t (*destroy)(void* instance),
                          const XuiPropDef* properties, uint32_t propertyCount, void** objectClass);
// Unregisters it and clears the global.
int32_t XuiClass_Unregister(const char16_t* name, void** objectClass);
void* XuiClass_GetBase(void* objectClass); // 0x82A15178

// The core's classes; XuiInit's registration sets them.
extern void* g_xuiElementClass;    // XuiElement
extern void* g_xuiVisualClass;     // XuiVisual
extern void* g_xuiTextClass;       // 0x82DA8F64, XuiText
extern void* g_xuiCanvasClass;     // XuiCanvas
extern void* g_xuiFigureClass;     // XuiFigure
extern void* g_xuiSceneClass;      // 0x82DA8F74, XuiScene
extern void* g_xuiGroupClass;      // XuiGroup
extern void* g_xuiSoundClass;      // XuiSound
extern void* g_xuiTransitionClass; // 0x82DA8F9C, XuiTransition
extern void* g_xuiEffectClass;     // XuiEffect

// Objects. A handle is a slot number and how often the slot was used, so a dead one stays dead.
// An object is a chain of records, each with its own handle: XuiElement's at the bottom, the class it was made as on top.
struct XuiObjectRecord
{
    void* handle = nullptr;                // 0x00, its handle
    XuiObjectRecord* base = nullptr;       // 0x04, its base class's record
    XuiObjectRecord* derived = nullptr;    // 0x08, the one derived from it
    XuiObjectRecord* outer = nullptr;      // 0x0C, the outer one, itself included
    uint32_t messageDepth = 0;             // 0x10, how many messages it's in
    uint32_t flags = 0;                    // 0x14, bit 0 once it has to be destroyed
    XuiClassRecord* objectClass = nullptr; // 0x18, its class
    int32_t (*objectProc)(void* object, XuiMessage* message, void* instance) = nullptr; // 0x1C
    void* instance = nullptr;             // 0x20, its instance
};
XuiObjectRecord* XuiObject_RecordFromHandle(void* object); // null for a dead handle
// The handle of the object's record of that class, looked for from the given record down, or null when it has none.
void* XuiGetClassObject(void* object, void* objectClass); // 0x82229B48
// Makes the object one of a class derived from its own, around the records it has, and gives the new outer handle.
int32_t XuiObject_CreateDerived(const char16_t* className, void* object, void** derived); // 0x82A1F168

// Messages.
int32_t XuiBubbleMessage(void* object, XuiMessage* message);       // 0x82229D08, up the parents until it's handled
int32_t XuiSendMessage_NoCheck(void* object, XuiMessage* message); // 0x82229F68, starts at the outer record
void XuiMessage_InitRender(XuiMessage* message, XuiRenderData* data, void* dc, uint32_t colour, int32_t blend); // 0x82A2EE00

// Property values. A bool, number or colour is in pointer's first four bytes, a string or object is the pointer there,
// and a vector's or quaternion's floats are in bytes.
constexpr uint32_t kXuiValueNone = 0;
constexpr uint32_t kXuiValueBool = 1;
constexpr uint32_t kXuiValueInteger = 2;
constexpr uint32_t kXuiValueUnsigned = 3;
constexpr uint32_t kXuiValueFloat = 4;
constexpr uint32_t kXuiValueString = 5;
constexpr uint32_t kXuiValueColor = 6;
constexpr uint32_t kXuiValueVector = 7;
constexpr uint32_t kXuiValueQuaternion = 8;
constexpr uint32_t kXuiValueObject = 9;
constexpr uint32_t kXuiValueCustom = 10;
uint32_t XuiValue_Number(const XUIElementPropVal* value); // a bool's, number's or colour's bits
float XuiValue_Float(const XUIElementPropVal* value);
const float* XuiValue_Floats(const XUIElementPropVal* value);
const char16_t* XuiValue_String(const XUIElementPropVal* value);
void XUIElementPropVal_SetBool(XUIElementPropVal* value, int32_t set);              // 0x82A23C68
void XUIElementPropVal_SetInt(XUIElementPropVal* value, int32_t number);            // 0x82A23CB0
void XUIElementPropVal_SetColor(XUIElementPropVal* value, uint32_t colour);         // 0x82A23D40
void XUIElementPropVal_SetQuaternion(XUIElementPropVal* value, const float* floats); // 0x82A23E60
void XUIElementPropVal_SetObject(XUIElementPropVal* value, void* object);           // 0x8226FFA0
int32_t XUIElementPropVal_Copy(XUIElementPropVal* out, const XUIElementPropVal* value); // 0x82A23EF8

// Property definitions. A definition's flags are XuiPropDef::flags, and its bool's bits in the instance its bit.
constexpr uint32_t kXuiPropIndexed = 1; // it has many values, picked by the index
// The library's defaults, for XuiPropDef::defaultValue; the Xbox has a static for each, and these are kept for good.
const void* XuiDefault_True(); // 0x82A1BDA0
const void* XuiDefault_Integer(int32_t number);
const void* XuiDefault_Unsigned(uint32_t number);
const void* XuiDefault_Float(float number);
const void* XuiDefault_Color(uint32_t colour);
const void* XuiDefault_Vector(float x, float y, float z);
const void* XuiDefault_Quaternion(float x, float y, float z, float w);

// The property objects a figure's Fill, Stroke and Gradient are start with this, which gives their definitions.
struct XuiPropObject
{
    const XuiPropDef* (*getDefinitions)(uint32_t* count); // 0x00
};

// Timelines. libraries/xui.h's XuiTimeline is the start of it.
struct XuiTimelineData;

// XuiElement's instance, 288 bytes on the Xbox.
struct XuiElementData
{
    void* object = nullptr;                // 0x00, its handle
    char16_t* id = nullptr;                // 0x04, "Id"
    int32_t loadNumber = 0;                // 0x08, its number in the tree it was loaded with
    float width = 60.0f;                   // 0x0C, "Width"
    float height = 30.0f;                  // 0x10, "Height"
    float opacity = 1.0f;                  // 0x14, "Opacity"
    XuiElementData* firstChild = nullptr;  // 0x18, its first child
    XuiElementData* lastChild = nullptr;   // 0x1C, its last child
    XuiElementData* next = nullptr;        // 0x20, the next element
    XuiElementData* previous = nullptr;    // 0x24, the one before
    XuiElementData* parent = nullptr;      // 0x28, its parent
    XuiElementData* firstEffect = nullptr; // 0x2C, its first effect
    float position[3] = {};                // 0x30, "Position"
    float scale[3] = {1.0f, 1.0f, 1.0f}; // 0x3C, "Scale"
    float rotation[4] = {0.0f, 0.0f, 0.0f, 1.0f}; // 0x48, "Rotation"
    float pivot[3] = {};                // 0x58, "Pivot"
    Matrix44 localMatrix = Matrix44_Scaling(1.0f, 1.0f, 1.0f); // 0x64, to its parent
    Matrix44 worldMatrix = Matrix44_Scaling(1.0f, 1.0f, 1.0f); // 0xA4, to the tree's root
    XuiTimelineData* timeline = nullptr; // 0xE4, its timeline
    uint32_t anchor = 0;                 // 0xE8, "Anchor", the bits below
    uint32_t blendMode = 0;              // 0xEC, "BlendMode", 0 its parent's
    uint32_t flags = 3;                  // 0xF0, the flags below
    XuiEffectRenderData* renderTarget = nullptr; // 0xF4, the texture it draws into
    float basePosition[3] = {};    // 0xF8, where it was when its parent's size was baseParentWidth
    float baseWidth = 60.0f;       // 0x104, and its size
    float baseHeight = 30.0f;      // 0x108
    float baseParentWidth = 1.0f;  // 0x10C, its parent's size then
    float baseParentHeight = 1.0f; // 0x110
    float baseScaleX = 1.0f;       // 0x114, and its scale
    float baseScaleY = 1.0f;       // 0x118
};
constexpr uint32_t kElementShown = 1;
constexpr uint32_t kElementMoved = 2;           // its matrices have to be made again
constexpr uint32_t kElementOwnTimelines = 8;    // its children's timelines aren't played or stopped with its own
constexpr uint32_t kElementLayingOut = 0x10;   // its children keep the size they were laid out from
constexpr uint32_t kElementScalesChildren = 0x20;
constexpr uint32_t kElementDesignTime = 0x40;
constexpr uint32_t kElementNoTimelineRecursion = 0x80;
constexpr uint32_t kElementColorWriteShift = 8; // four bits
constexpr uint32_t kElementClipChildren = 0x1000;
constexpr uint32_t kElementNotRunning = 0x2000; // it was made to stay as it is, so timelines don't play
constexpr uint32_t kElementEnableEffects = 0x4000;
constexpr uint32_t kElementRedraw = 0x8000;
constexpr uint32_t kElementNoFocusRecursion = 0x10000;
constexpr uint32_t kElementDrawnToTexture = 0x40000;

constexpr uint32_t kAnchorLeft = 1;
constexpr uint32_t kAnchorTop = 2;
constexpr uint32_t kAnchorRight = 4;
constexpr uint32_t kAnchorBottom = 8;
constexpr uint32_t kAnchorCenterX = 0x10;
constexpr uint32_t kAnchorCenterY = 0x20;
constexpr uint32_t kAnchorScaleX = 0x40; // with left and right: its scale changes instead of its width
constexpr uint32_t kAnchorScaleY = 0x80;

XuiElementData* XuiElement_FromHandle(void* object); // its instance, or null for a dead handle or no element
int32_t XuiElement_ObjectProc(void* object, XuiMessage* message, void* instance); // 0x82229F48

// The element tree. Handles can be of any of the object's records, and the ones given out are outer handles.
int32_t XuiElementInsertChild(void* parent, void* child, void* previous, void* next); // 0x82A25078
int32_t XuiElementGetPrevious(void* element, void** previous);             // 0x82A25000, the element before it
int32_t XuiElementUnlink(void* element);                                     // 0x82A24FB8, takes it from its parent
int32_t XuiElementIsDescendant(void* object, void* descendant, void** child); // 0x82265D20, child: object's on the way
void XuiSetLoading(int32_t loading); // 0x82A24E70, on this thread; nothing is told of new parents while it is
bool XuiIsLoading();        // 0x82259DD8, whether it is
int32_t XuiElementInit(void* element, void* initData);                        // 0x82A275C8, tells the tree it's loaded

// Places and sizes.
int32_t XuiElementSetPosition(XuiElementData* element, const float* position); // 0x82242968
int32_t XuiElement_SetBounds(XuiElementData* element, float width, float height); // 0x82A1CA88
void XuiElement_CacheLayout(XuiElementData* element, float width, float height); // 0x822428D8, as the anchors' start
int32_t XuiElement_LayOutChildren(XuiElementData* element, float width, float height); // 0x82A2DCB0, by their anchors
// Lays the element out for its parent's new size; with reset set, as for the size it was made for.
int32_t XuiElement_ApplyAnchor(void* element, uint32_t anchor, float width, float height, int32_t reset); // 0x82A2DA38
// Gives the element the other's size and parent's size to be laid out from.
void XuiElement_CopyLayoutReference(XuiElementData* element, const XuiElementData* other);
int32_t XuiElementGetAnchor(void* element, uint32_t* anchor);                  // 0x82A25350
int32_t XuiElementSetPivot(void* element, const float* pivot);                 // 0x82A251B8
void XuiElement_PrepareRender(XuiElementData* element);                        // 0x8222A3A8, makes its matrices
int32_t XuiElementGetWorldMatrix(void* element, Matrix44* matrix);            // 0x82A250C8, to the tree's root

// Drawing.
struct XuiClipPlanes;
struct XuiRenderSavedState // the dc's state before an element changed it
{
    uint32_t colour;           // 0x00, the colour
    int32_t blendMode;         // 0x04, the blend mode
    uint32_t channels;         // 0x08, the channels written
    XuiClipPlanes* clipPlanes; // 0x0C, the clipping, when the element set its own
};
// Applies the element's transform, opacity, blending and clipping to the dc, and puts back what was there.
int32_t XuiElementBeginRender(void* element, XuiRenderData* data, XuiRenderSavedState* saved);              // 0x8223F9D8
int32_t XuiElementEndRender(void* element, XuiRenderData* data, XuiRenderSavedState* saved); // 0x821DA650
// Has the element drawn once more on top of everything in its canvas, or no longer, with add clear.
void XuiElement_SetDrawnOnTop(void* element, int32_t add, const XuiRenderData* data); // 0x82A3C390

// Timelines and frames; more are in libraries/xui.h.
int32_t XuiElementSetTimeline(void* element, XuiTimelineData* timeline); // 0x82A254C8
int32_t XuiElementIsNotRunning(void* element);                           // 0x821DB308
// Port-only: plays the range the timeline plays now once more, from its end; 0x822299E8 does it inline.
int32_t XuiTimeline_ShowEnd(XuiTimeline* timeline);
void XuiTimers_KillObject(void* object);                                 // 0x82A2D160
int32_t XuiElementStopTimeline(void* element, int32_t recurse);          // 0x82A25518

// Focus. A user of 255 is any.
extern int32_t g_usersShareFocus; // set while all users share one focus
extern uint32_t g_xuiInitFlags;   // XuiInit's flags; 1 leaves the keyboard's keys to text
int32_t XuiElementSetUserFocus(void* element, uint8_t user);             // 0x82A27CA8, null takes it from the user
int32_t XuiElementInitFocus(void* element, uint8_t user, int32_t force); // 0x82A293C0, to the first that wants it
int32_t XuiElementInitFocusInProgress();                                 // 0x82A24798
void* XuiElementGetFocusInside(void* element);                           // 0x82A26BC0
bool XuiElementContainsFocus(void* element);                             // 0x82A26B18
int32_t XuiElementIsFocusable(void* element, int32_t* focusable);        // 0x82A26A98
int32_t XuiElement_IsFocusableControl(void* element);                    // 0x82A27ED0
int32_t XuiElementEnableInput(void* element, int32_t enable);            // 0x82A24EC8
int32_t XuiElement_IsInputEnabled(void* element);        // 0x82A24F20, whether its input's enabled
int32_t XuiElement_IsFocusRecursionDisabled(void* element);              // 0x82A25F78
// The control next to the element (mode 0), before it (1), or first (2) or last (3) in it that can take the focus.
void* XuiElement_FindFocusTarget(void* element, uint32_t mode, int32_t enabledOnly,
                                            int32_t shownOnly); // 0x82A28370

// Scenes and paths.
const char16_t* XuiElementGetBasePath(void* element);                    // 0x82A2FA10, the nearest parent's that has one
int32_t XuiElement_SendSetBasePath(void* element, const char16_t* path); // 0x82A25ED8
const char16_t* XuiElementGetVisualPrefix(void* element);                // 0x82A25E28
int32_t XuiElementSetVisualPrefix(void* element, const char16_t* prefix); // 0x82A25E80

// Resources. A locator is "protocol://path", and a file in a package "package#path".
bool XuiTypeface_IsLocator(const char16_t* path); // 0x82A2AE60
// Joins a file's name to a base path; the result is XuiAlloc'd. A name that's a locator already is an error.
int32_t XuiResourceComposeLocator(char16_t** out, const char16_t* basePath, const char16_t* path); // 0x82A2AF08

// Typefaces: by name, or null, and the default one, or null.
const XuiTypeface* XuiTypeface_Find(const char16_t* name); // 0x82A236B0
const XuiTypeface* XuiTypeface_Default();                  // 0x82A23730

// An object of a .xur file with its children, from which any number of objects can be made. The skin keeps its visuals'.
struct XuiXurObject;
// Finds a visual of the skin by its name, with the prefix first; path is its skin's, for the base path.
int32_t XuiVisual_Find(const char16_t* name, const char16_t* prefix, XuiXurObject** object, const char16_t** path,
                       int32_t* prefixed); // 0x82202400
int32_t XuiVisual_Create(const char16_t* name, const char16_t* prefix, void** visual, uint32_t flags); // 0x821EE1E8
// Makes the object with its children. With init set they're told they are loaded; with play set timelines start.
int32_t XuiXur_CreateFromNode(XuiXurObject* node, void** object, int32_t init, int32_t play,
                                           int32_t share); // 0x82A29780
// The node's children, its class's name, and a property the file gives it, by name, or null.
uint32_t XuiXurObject_ChildCount(const XuiXurObject* node);
XuiXurObject* XuiXurObject_Child(XuiXurObject* node, uint32_t index);
const char16_t* XuiXurObject_ClassName(const XuiXurObject* node);
const XUIElementPropVal* XuiXurObject_Property(const XuiXurObject* node, const char16_t* name);

int32_t XuiGroup_ObjectProc(void* object, XuiMessage* message, void* instance); // 0x821CD128
