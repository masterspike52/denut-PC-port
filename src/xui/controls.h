#pragma once

#include <cstdint>
#include <cstring>
#include <new>
#include <vector>

#include "core/math.h"
#include "game/app.h"
#include "game/xui_list.h"
#include "libraries/xui.h"
#include "xui/object.h"
#include "xui/render.h"

// XUI's built-in controls. Offsets in comments are the Xbox's.

struct XuiSetImageData;

// The messages the controls answer.
constexpr uint32_t kXmControlGetCheck = 2000;
constexpr uint32_t kXmControlSetCheck = 2001;
constexpr uint32_t kXmControlGetEnable = 2002;
constexpr uint32_t kXmControlSetEnable = 2003;
constexpr uint32_t kXmGetCheckedButton = 2004; // a radio group's checked button
constexpr uint32_t kXmSetCheckedButton = 2005; // checks a radio group's button
constexpr uint32_t kXmShowVisualState = 2006; // plays the visual state's frames
constexpr uint32_t kXmGetCurrentItem = 2007; // the current item
constexpr uint32_t kXmSetCurrentItem = 2008; // changes it
constexpr uint32_t kXmGetItemControl = 2009; // the control of an item
constexpr uint32_t kXmGetTopItem = 2010; // the top item
constexpr uint32_t kXmSetTopItem = 2011; // scrolls to one
constexpr uint32_t kXmCountItems = 2012; // a count of items
constexpr uint32_t kXmInsertItems = 2013; // inserts items
constexpr uint32_t kXmDeleteItems = 2014; // deletes items
constexpr uint32_t kXmControlGetText = 2015;
constexpr uint32_t kXmControlSetText = 2016;
constexpr uint32_t kXmControlGetImage = 2017;
constexpr uint32_t kXmControlSetImage = 2018;
constexpr uint32_t kXmGetItemCheck = 2019; // an item's check
constexpr uint32_t kXmSetItemCheck = 2020; // changes it
constexpr uint32_t kXmPress = 2021; // presses the control
constexpr uint32_t kXmNavigate = 2022; // a navigation
constexpr uint32_t kXmSetScrollEndState = 2023; // a scroll end's state
constexpr uint32_t kXmGetItemEnable = 2024; // whether an item's enabled
constexpr uint32_t kXmSetItemEnable = 2025; // changes it
constexpr uint32_t kXmMessageBoxResult = 2028;
constexpr uint32_t kXmGetSmoothScroll = 2034; // a list's smooth scrolling
constexpr uint32_t kXmSetSmoothScroll = 2035; // changes it
constexpr uint32_t kXmControlGetPressed = 2039; // whether the control's pressed
constexpr uint32_t kXmControlSetPressed = 2040; // changes it
constexpr uint32_t kXmGetHtmlSource = 2043; // an HTML control's text
constexpr uint32_t kXmGetTabStopControl = 2048; // the first control of a tab stop
constexpr uint32_t kXmGetNavigationInfo = 2051; // where an item navigates to
constexpr uint32_t kXmSetNavigationInfo = 2052; // changes it
constexpr uint32_t kXmSetScrollRange = 2056; // a scroll bar's range
constexpr uint32_t kXmGetItemSize = 2059; // an item's size
constexpr uint32_t kXmLaidOut = 2061; // the element was laid out for a new size

// Message 14's kinds.
constexpr int32_t kXnPress = 1;
constexpr int32_t kXnSetFocus = 2;
constexpr int32_t kXnKillFocus = 3;
constexpr int32_t kXnSelChanged = 4;
constexpr int32_t kXnScrollEnd = 5;
constexpr int32_t kXnItemCheckChanged = 6;
constexpr int32_t kXnPressing = 7;
constexpr int32_t kXnValueChanging = 10;
constexpr int32_t kXnValueChanged = 11;
constexpr int32_t kXnScrollBarMoved = 14;
constexpr int32_t kXnHtmlLayout = 17;

// A navigation's directions, in messages 2022 and 2048 and XuiControl_FindNavigation.
constexpr uint32_t kXuiNavigateUp = 0;
constexpr uint32_t kXuiNavigateDown = 1;
constexpr uint32_t kXuiNavigateLeft = 2;
constexpr uint32_t kXuiNavigateRight = 3;
constexpr uint32_t kXuiNavigateTabForward = 4;
constexpr uint32_t kXuiNavigateTabBackward = 5;

// What XuiInput_GetNavDirection gives for a key.
constexpr int32_t kXuiKeyLeft = 1;
constexpr int32_t kXuiKeyRight = 2;
constexpr int32_t kXuiKeyUp = 3;
constexpr int32_t kXuiKeyDown = 4;
constexpr int32_t kXuiKeyPageUp = 5;
constexpr int32_t kXuiKeyPageDown = 6;
constexpr int32_t kXuiKeyTab = 7;

constexpr int32_t kXuiErrorItem = static_cast<int32_t>(0x80300021);
constexpr int32_t kXuiErrorAssociation = static_cast<int32_t>(0x80300022);
constexpr int32_t kXuiErrorNoVisual = static_cast<int32_t>(0x80300025);
constexpr int32_t kXuiErrorNoFrames = static_cast<int32_t>(0x80300026);
constexpr int32_t kXuiErrorNoListItem = static_cast<int32_t>(0x80300017);

constexpr uint8_t kXuiAnyUser = 255;

// Message 2006's data: how the focus just changed, when it did.
struct XuiShowStateData
{
    int32_t focusChanged; // 0x00, set when hasFocus says how the focus changed
    int32_t hasFocus;     // 0x04, set when the control got it
    int32_t unk08;
    int32_t unk0C;
};

// Characters in a colour of their own as message 2015 gives them, laid out like ListItemColumn's colourStart to colour.
struct XuiTextRunData
{
    int32_t first;             // 0x00
    int32_t last;              // 0x04, the last one
    uint32_t backgroundColour; // 0x08, the colour behind them, or 0
    uint32_t colour;           // 0x0C, their colour
};

// Message 2015's data: the item and text association asked for, then the text and how it's drawn.
struct XuiGetTextData
{
    int32_t itemIndex;    // 0x00
    int32_t association;  // 0x04, 0 for the control's own text
    int32_t isItem;       // 0x08, set when itemIndex is an item
    const char16_t* text; // 0x0C
    float pointSize;      // 0x10, the point size, or -1 for the presenter's
    uint32_t forDisplay;  // 0x14
    float scroll;         // 0x18, how far the text is scrolled up
    uint32_t style;       // 0x1C, the text style, which starts as the presenter's
    int32_t runCount;     // 0x20, how many runs runs has
    const XuiTextRunData* runs; // 0x24, the characters in colours of their own
};

// Message 2017's data: the item and image association asked for, then the image's path, brush or object.
struct XuiGetImageData
{
    int32_t itemIndex;    // 0x00
    int32_t association;  // 0x04
    int32_t isItem;       // 0x08, set when itemIndex is an item
    void* needsReload;    // 0x0C, set when the image has to be read again
    const char16_t* path; // 0x10
    void* brush;          // 0x14, a brush
    void* imageObject;    // 0x18, an XUI object that's drawn as the image
};

// Message 2043's data: an HTML control's text and the number of its changes.
struct XuiHtmlSourceData
{
    uint32_t revision;    // 0x00
    int32_t itemIndex;    // 0x04, the item and association asked for
    int32_t association;  // 0x08
    int32_t unk0C;        // 0x0C
    const char16_t* text; // 0x10
};

// Message 2021's data: who presses the control and how.
struct XuiPressData
{
    int32_t wasPressed; // 0x00, set once it was pressed
    uint8_t user;       // 0x04, the user
    int32_t isKeyPress; // 0x08, set for a key's press
};

// Messages 2051 and 2052's data: where a press of an item, or of the control, navigates to.
struct XuiNavigationInfo
{
    int32_t itemIndex;              // 0x00, the item
    const char16_t* path;           // 0x04, the scene's path
    int32_t staysVisible;           // 0x08, whether the scene left stays shown
    uint32_t sourceTransition;      // 0x0C, the transitions' indices
    uint32_t destinationTransition; // 0x10
};

// Message 2059's data: the size an item is about to get, which the list's owner may change.
struct XuiItemSizeData
{
    int32_t itemIndex; // 0x00, the item
    int32_t isCurrent; // 0x04, set when it's the current one
    float width;       // 0x08, its width
    float height;      // 0x0C, its height
};

// Messages 2034 and 2035's data: a list's smooth scrolling.
struct XuiSmoothScrollData
{
    uint32_t unk00;
    int32_t isSmooth;   // 0x04, whether it scrolls smoothly
    float baseSpeed;    // 0x08, the base speed
    float acceleration; // 0x0C, the acceleration
    float maxSpeed;     // 0x10, the maximum speed
    float currentSpeed; // 0x14, the speed now, below 0 while it scrolls up
};

// Message 2056's data: what a scroll bar shows.
struct XuiScrollRangeData
{
    int32_t total;       // 0x00, the total
    int32_t firstInView; // 0x04, the first in view
    int32_t inViewCount; // 0x08, how many are in view
};

// XuiControl's instance, 64 bytes on the Xbox.
struct XuiControlData
{
    void* object = nullptr;    // 0x00, its object
    char16_t* classOverride = nullptr; // 0x04, "ClassOverride"
    char16_t* visualName = nullptr;    // 0x08, "Visual"
    int32_t tabIndex = -1; // 0x0C, its tab index, for a list's items the item
    uint32_t flags = 1;    // 0x10, the flags below
    char16_t* navLeft = nullptr;        // 0x14, "NavLeft"
    char16_t* navRight = nullptr;       // 0x18, "NavRight"
    char16_t* navUp = nullptr;          // 0x1C, "NavUp"
    char16_t* navDown = nullptr;        // 0x20, "NavDown"
    char16_t* navTabForward = nullptr;  // 0x24, "NavTabForward"
    char16_t* navTabBackward = nullptr; // 0x28, "NavTabBackward"
    char16_t* text = nullptr;           // 0x2C, "Text"
    float pointSize = -1.0f;      // 0x30, "PointSize"
    char16_t* imagePath = nullptr; // 0x34, "ImagePath"
    uint8_t pressUser = 255;   // 0x38, the user who pressed it
    uint32_t textRevision = 0; // 0x3C, counts the changes of its text
};
constexpr uint32_t kControlEnabled = 1;
constexpr uint32_t kControlUnfocusedInput = 2;
constexpr uint32_t kControlVisualApplied = 4;
constexpr uint32_t kControlPressed = 8;
constexpr uint32_t kControlNavigating = 0x10;

// XuiListItem's instance, 48 bytes on the Xbox.
struct XuiListItemData
{
    void* object = nullptr;          // 0x00
    uint32_t layout = 0;             // 0x04, "Layout", the list's below
    uint32_t flags = 0;              // 0x08, the flags below
    float selectedSize[3] = {};      // 0x0C, "SelectedSize"
    float itemSpacing[3] = {};       // 0x18, "InterItemSpacing"
    float scrollBaseSpeed = 180.0f;  // 0x24, "SmoothScrollBaseSpeed"
    float scrollMaxSpeed = 1080.0f;  // 0x28, "SmoothScrollMaxSpeed"
    float scrollAcceleration = 3.0f; // 0x2C, "SmoothScrollAcceleration"
};
constexpr uint32_t kListItemCheckable = 2;
constexpr uint32_t kListItemKeepSizeUnfocused = 4;
constexpr uint32_t kListItemSmoothScroll = 8;

// The size and place of one of a list's items, 20 bytes.
struct XuiListItemSize
{
    int32_t itemIndex = 0; // 0x00, the item
    float width = 0.0f;  // 0x04, its width
    float height = 0.0f; // 0x08, its height
    int32_t isCurrent = 0;    // 0x0C, set when it's the current one
    int32_t needsMeasure = 0; // 0x10, set when the size has to be asked for again
};

// The ring of item sizes a list keeps, 16 bytes on the Xbox.
struct XuiListSizeRing
{
    std::vector<XuiListItemSize> sizes; // 0x00
    int32_t count = 0;                  // 0x08, how many it has
    int32_t first = 0;                  // 0x0C, where the first is

    int32_t Capacity() const { return static_cast<int32_t>(sizes.size()); }
    XuiListItemSize& operator[](int32_t index) { return sizes[(first + index) % sizes.size()]; }
};

// XuiList's instance, 248 bytes on the Xbox.
struct XuiListData
{
    void* object = nullptr;          // 0x00
    int32_t isCheckable = 0;         // 0x04, whether its items can be checked
    int32_t keepsSizeUnfocused = 1;  // 0x08, whether the current item stays big without the focus
    int32_t hasFocus = 0;            // 0x0C, set while it has the focus
    int32_t currentIsHigher = 0;     // 0x10, set when the current item's higher than the others
    int32_t currentIsWider = 0;      // 0x14, and when it's wider
    int32_t hasItemSizes = 0;        // 0x18, set when each item has its own size, which 2059 asks for
    int32_t focusDidNotFit = 0;      // 0x1C, set when the item with the focus didn't fit
    void* scrollEndLast = nullptr;   // 0x20, its scroll end at the bottom or right
    void* scrollEndFirst = nullptr;  // 0x24, the one at the top or left
    void* scrollBar = nullptr;       // 0x28, its scroll bar
    void* itemGroup = nullptr;       // 0x2C, its "ListItemGroup"
    void* watermark = nullptr;       // 0x30, its "ListWatermark"
    float skinItemWidth = 0.0f;      // 0x34, an item's width in the skin
    float skinItemHeight = 0.0f;     // 0x38, and height
    float itemWidth = 0.0f;          // 0x3C, an item's width now
    float itemHeight = 0.0f;         // 0x40, and height
    float skinCurrentHeight = 0.0f;  // 0x44, the current item's height in the skin
    float skinCurrentWidth = 0.0f;   // 0x48, and width
    float currentHeight = 0.0f;      // 0x4C, the current item's height now
    float currentWidth = 0.0f;       // 0x50, and width
    float spacingDown = 0.0f;        // 0x54, the space between items down
    float spacingAcross = 0.0f;      // 0x58, and across
    int32_t scrollsSmoothly = 0;     // 0x64, whether it scrolls smoothly
    float scrollBaseSpeed = 0.0f;    // 0x68, at what speed to start with
    float scrollMaxSpeed = 0.0f;     // 0x6C, at most
    float scrollAcceleration = 0.0f; // 0x70, and how much faster at each repeat
    int32_t scrollState = 0;         // 0x74, 1 scrolls down or right, 2 up or left, 3 and 4 the same for a held key
    float scrollSpeed = 0.0f;        // 0x78, the speed now, a second
    int32_t scrollTarget = 0;        // 0x7C, the item it scrolls to
    uint32_t scrollTime = 0;         // 0x80, when it last moved
    float elapsedTime = 0.0f;        // 0x84, the seconds since
    float marginRight = 0.0f;        // 0x88, the space kept free on the right
    float marginBottom = 0.0f;       // 0x8C, and at the bottom
    Vec4 firstItemPosition{};        // 0x90, where the first item sits
    uint32_t itemAnchor = 0;         // 0x9C, the items' anchor
    uint32_t layout = 0;             // 0xA0, the layout below
    int32_t makesItemsToFit = 0;     // 0xA4, set when the list makes as many items as fit
    XuiXurObject* skinItem = nullptr; // 0xA8, the skin's item, which its items are made from
    std::vector<void*> items;         // 0xAC and 0xB0, its items
    std::vector<void*> scrollItems;   // 0xB4 and 0xB8, the items it scrolls in with
    XuiListSizeRing topSizes;         // 0xBC, the sizes from the top item
    XuiListSizeRing lastPageSizes;    // 0xCC, the sizes of the last page
    int32_t currentControlIndex = -1; // 0xDC, which of items is the current item, or -1
    int32_t itemsPerColumn = 0;       // 0xE0, the items in a column
    int32_t itemsPerRow = 0;          // 0xE4, and in a row
    int32_t topItem = -1;             // 0xE8, the top item
    int32_t currentItem = -1;         // 0xEC, the current item
    int32_t itemCount = 0;            // 0xF0, how many items there are
    uint32_t flags = 0;               // 0xF4, the flags below
};
constexpr uint32_t kListWrap = 1;
constexpr uint32_t kListTakesFocus = 2;    // while the list itself is given the focus
constexpr uint32_t kListKeepsMargins = 4;  // the items leave marginRight and marginBottom free

// A list's layouts: a column, a row, ones whose items stay in place, and grids filled along rows or columns.
constexpr uint32_t kListVertical = 0;
constexpr uint32_t kListHorizontal = 1;
constexpr uint32_t kListVerticalFixed = 2;
constexpr uint32_t kListHorizontalFixed = 3;
constexpr uint32_t kListVerticalGrid = 4;
constexpr uint32_t kListHorizontalGrid = 5;

struct XuiEmptyData // the instance of a class that keeps nothing but its handle
{
    void* object = nullptr; // 0x00
};

// What each built-in class's instances are made and deleted with.
template <typename Data>
int32_t XuiInstance_Create(void* object, void** instance)
{
    auto* const data = new (std::nothrow) Data;
    if (!data)
        return kXuiErrorMemory;
    data->object = object;
    *instance = data;
    return 0;
}
template <typename Data>
int32_t XuiInstance_Delete(void* instance)
{
    delete static_cast<Data*>(instance);
    return 0;
}

using XuiPropGetter = int32_t (*)(uint32_t index, void* object, XUIElementPropVal* value);
using XuiPropSetter = int32_t (*)(uint32_t index, void* object, const XUIElementPropVal* value);
// A definition of a property at the offset in the instance; flags are the Xbox's.
inline XuiPropDef XuiMakeProp(const char16_t* name, uint32_t type, size_t offset, const void* value, uint32_t flags = 0,
                              XuiPropSetter setter = nullptr, XuiPropGetter getter = nullptr)
{
    return {flags, 0, static_cast<uint32_t>(offset), 0, name, type, value, nullptr, getter, setter, nullptr, nullptr};
}
// The same for a bool that's the bit of a word.
inline XuiPropDef XuiMakeBoolProp(const char16_t* name, size_t offset, uint32_t bit, const void* value,
                                  XuiPropSetter setter = nullptr, uint32_t flags = 0)
{
    return {flags, 0,       static_cast<uint32_t>(offset), bit,     name,    kXuiValueBool, value,
            nullptr, nullptr, setter,                        nullptr, nullptr};
}
// Sets a kept string's setter's value; a value that's no string is an error.
inline int32_t XuiSetStringProp(char16_t** string, const XUIElementPropVal* value)
{
    if (value->type != kXuiValueString)
        return kXuiErrorArgument;
    return XuiClass_XuiCopyString(string, XuiValue_String(value));
}

// Registers the built-in controls, in the order XuiInit does, and lets them go.
int32_t XuiControls_Register();
void XuiControls_Unregister();
// The ones derived from XuiScene, which is registered later.
int32_t XuiSceneControls_Register();
void XuiSceneControls_Unregister();
// A file's part of them.
int32_t XuiButtonControls_Register();
int32_t XuiListControls_Register();
int32_t XuiPresenters_Register();
int32_t XuiEditControls_Register();
int32_t XuiRangeControls_Register();
int32_t XuiComboControls_Register();

// The built-in classes; their registration sets them.
extern void* g_xuiControlClass;        // XuiControl
extern void* g_xuiLabelClass;          // XuiLabel
extern void* g_xuiButtonClass;         // XuiButton
extern void* g_xuiNavButtonClass;      // XuiNavButton
extern void* g_xuiBackButtonClass;     // XuiBackButton
extern void* g_xuiCheckboxClass;       // XuiCheckbox
extern void* g_xuiRadioButtonClass;    // XuiRadioButton
extern void* g_xuiRadioGroupClass;     // XuiRadioGroup
extern void* g_xuiTextPresenterClass;  // 0x82DA8F90, XuiTextPresenter
extern void* g_xuiListItemClass;       // 0x82DA8FA0, XuiListItem
extern void* g_xuiScrollEndClass;      // 0x82DA8FA4, XuiScrollEnd
extern void* g_xuiScrollBarClass;      // 0x82DA8FA8, XuiScrollBar
extern void* g_xuiListClass;           // 0x82DA8FAC, XuiList
extern void* g_xuiCommonListClass;     // 0x82DA8FB0, XuiCommonList
extern void* g_xuiComboBoxClass;       // XuiComboBox
extern void* g_xuiComboBoxListClass;   // XuiComboBoxList
extern void* g_xuiEditClass;           // 0x82DA8FBC, XuiEdit
extern void* g_xuiCaretClass;          // 0x82DA8FC0, XuiCaret
extern void* g_xuiMessageBoxClass;     // XuiMessageBox
extern void* g_xuiImagePresenterClass; // 0x82DA8FC8, XuiImagePresenter
extern void* g_xuiImageClass;          // 0x82DA8FCC, XuiImage
extern void* g_xuiNineGridClass;       // 0x82DA8FD4, XuiNineGrid
extern void* g_xuiSliderClass;         // XuiSlider
extern void* g_xuiProgressBarClass;    // XuiProgressBar
extern void* g_xuiVideoClass;          // 0x82DAAE28, XuiVideo

// Making the messages; each points the message at the data.
void XuiMessage_InitGetNavigationInfo(XuiMessage* message, XuiNavigationInfo* data, int32_t item);        // 0x82A2EF60
void XuiMessage_InitSetNavigationInfo(XuiMessage* message, XuiNavigationInfo* data, int32_t item, const char16_t* path,
                        int32_t stayVisible, uint32_t source, uint32_t destination);         // 0x82A2EFB0
// Zeroes the notify's own data and points the notify at it.
void XuiNotify_AttachData(XuiNotifyData* notify, void* data, uint32_t size);                 // 0x82A2F040
// Makes the message notify 14 of the kind, from the source.
void XuiMessage_InitNotify(XuiMessage* message, XuiNotifyData* notify, int32_t kind, void* source); // 0x82A0FD78
void XuiMessage_InitPressNotify(XuiMessage* message, XuiNotifyData* notify, uint8_t* data, void* source,
                            uint8_t user); // 0x82A2F158, a press
void XuiMessage_InitSetFocusNotify(XuiMessage* message, XuiNotifyData* notify, void** data, void* source,
                            void* previous); // 0x82A2F090, the focus came
void XuiMessage_InitKillFocusNotify(XuiMessage* message, XuiNotifyData* notify, void** data, void* source,
                            void* next); // 0x82A2F0D0, the focus went
void XuiMessage_InitSelChangedNotify(XuiMessage* message, XuiNotifyData* notify, int32_t* data, void* source, int32_t item,
                            int32_t previous); // 0x82A2F110, the current item changed
void XuiMessage_InitItemCheckChangedNotify(XuiMessage* message, XuiNotifyData* notify, int32_t* data, void* source, int32_t item,
                            int32_t check); // 0x82A2F1E0, an item's check changed
void XuiMessage_InitPressingNotify(XuiMessage* message, XuiNotifyData* notify, XuiPressingData* data, void* source,
                            uint8_t user, int32_t again); // 0x82A2F198, about to be pressed
void XuiMessage_InitValueChangingNotify(XuiMessage* message, XuiNotifyData* notify, int32_t* data, void* source, int32_t old,
                             int32_t value); // 0x82A2F988, a value is about to change
void XuiMessage_InitValueChangedNotify(XuiMessage* message, XuiNotifyData* notify, int32_t* data, void* source,
                             int32_t value); // 0x82A2F9D0, it changed
void XuiMessage_InitShowState(XuiMessage* message, XuiShowStateData* data);            // 0x82A2F300, message 2006
void XuiMessage_InitShowFocusState(XuiMessage* message, XuiShowStateData* data, int32_t focus);   // 0x82A2F338
void XuiMessage_InitGetItemControl(XuiMessage* message, XuiCurrentItemData* data, int32_t item);        // 0x82A2F390
void XuiMessage_InitInsertItems(XuiMessage* message, int32_t* data, int32_t index, int32_t count);   // 0x82A2F480
void XuiMsgInit_XM_CONTROL_GET_TEXT(XuiMessage* message, XuiGetTextData* data, int32_t item, int32_t association,
                                    int32_t isItem); // 0x82A2F588
void XuiMsgInit_XM_CONTROL_GET_IMAGE(XuiMessage* message, XuiGetImageData* data, int32_t item, int32_t association,
                                     int32_t isItem); // 0x82A2F5E0
void XuiMessage_InitPress(XuiMessage* message, XuiPressData* data, uint8_t user);              // 0x82A2F818
void XuiMessage_InitNavigate(XuiMessage* message, XuiNavigateData* data, uint32_t direction, void* from); // 0x82A2F868
void XuiMessage_InitGetTabStopControl(XuiMessage* message, XuiNavigateData* data, uint32_t mode, void* from);      // 0x82A2F8A8
void XuiMessage_InitGetItemSize(XuiMessage* message, XuiItemSizeData* data, int32_t item, int32_t current, float width,
                        float height); // 0x82A2F7B8

// Sending them.
int32_t XuiControl_SendShowState(void* control);                                   // 0x82A2FE28, shows the control's state
int32_t XuiControl_SendShowFocusState(void* control, int32_t focus);              // 0x82A2FE68, as the focus comes or goes
int32_t XuiList_GetItemCheck(void* list, int32_t index);                       // 0x82A2FF40, an item's check
int32_t XuiList_SetItemCheck(void* list, int32_t index, int32_t check);        // 0x82A2FC50
int32_t XuiControl_SetPressed(void* control, int32_t pressed);                  // 0x82A2FDE0
int32_t XuiButton_IsPressed(void* control);                               // 0x82A2FD98, message 2039's value
int32_t XuiControl_NotifySelChanged(void* list, int32_t item, int32_t previous); // 0x82A2FB50
int32_t XuiList_SelectAndScrollTo(void* list, int32_t index);    // 0x82A301A8, selects it and scrolls to it
int32_t XuiCommonList_SetItemText(void* list, int32_t index, const char16_t* text);  // 0x82A2FFD0
int32_t XuiCommonList_SetItemImage(void* list, int32_t index, const char16_t* path); // 0x82A30080
const char16_t* XuiComboBox_GetItemText(void* list, int32_t index);       // 0x82A30028
int32_t XuiControl_GetNavigationInfo(void* control, int32_t item, XuiNavigationInfo* info); // 0x82A301F8
int32_t XuiControl_SetNavigationInfo(void* control, int32_t item, const char16_t* path, int32_t stayVisible, uint32_t source,
                        uint32_t destination);                            // 0x82A30260
int32_t XuiHtmlControl_SetScrollEndState(void* scrollEnd, int32_t state); // 0x82A0FF20, message 2023
int32_t XuiHtmlControl_SetScrollBar(void* scrollBar, int32_t total, int32_t position, int32_t visible); // 0x82A0FF68
// Tells the control's parents it's about to be pressed; nonzero when one of them won't have it.
int32_t XuiControl_NotifyPressing(void* control, uint8_t user, int32_t again); // 0x82A31500
int32_t XuiControl_NotifyPressed(void* control, uint8_t user);                // 0x82A31578, tells them it was pressed
// Bubbles a notify without data of its own from the control to its parents.
int32_t XuiHtmlPresenter_NotifyParents(void* control, int32_t kind);      // 0x82A0FFB8

// Whether the control, or with above set one of its parents too, has the focus turned off.
int32_t XuiControl_FocusDisabledAbove(void* control, int32_t above);      // 0x82A2FAB0
// The control that shows the element: the first parent above any groups and visuals that is one.
void* XuiHtmlPresenter_ParentControl(void* element);                      // 0x82A2E098

// A text presenter's font, which is made when it has none yet, style and line spacing.
void* XuiTextPresenter_GetFont(void* element);                            // 0x82A24A98
uint32_t XuiTextPresenter_GetTextStyle(void* element);                    // 0x82A24B58
int32_t XuiTextPresenter_SetTextStyle(void* element, uint32_t style);     // 0x82A24B00
int32_t XuiTextPresenter_GetLineSpacing(void* element);         // 0x82A24B90

// The control's visual, tab index and navigation.
int32_t XuiControl_ApplyVisualFromHandle(void* control);                  // 0x82240480
int32_t XuiControl_GetTabIndex(void* control);                            // 0x82A249D0
int32_t XuiControl_SetTabIndex(void* control, int32_t index);             // 0x82A24A10
int32_t XuiControlShowState(void* control);                               // 0x82A248F8
int32_t XuiControlShowFocusState(void* control, int32_t focus);           // 0x82A24958
// Plays the frames of a visual from start to end, or from start2 to end2 when it has no such frames.
int32_t XuiControlPlayStateFrames(void* control, const char16_t* start, const char16_t* end, const char16_t* start2,
                                  const char16_t* end2); // 0x82A26ED8
int32_t XuiInput_GetNavDirection(const void* key, int32_t keyboard);      // 0x82A24670

// The tab indices of an element's children: gives a control the next one, or all of them theirs.
void XuiScene_NumberControl(void* parent, void* control, int32_t* next);  // 0x82A2DFC8
int32_t XuiScene_NumberAllControls(void* parent);                    // 0x82A2DF68, their count
// The element at a path of ids split by '\', where ".." is the parent, or null.
void* XuiElement_FindByPath(void* element, const char16_t* path);      // 0x82A48638
// Presses the control for a key when it's the control's own; 0x5840 also takes Enter and Space, 0x5841 Escape.
void XuiButton_PressWithKey(void* control, XuiMessage* message, uint32_t key);    // 0x82A31A48

// The control each user holds down, and the one held when all users share a focus.
extern int32_t g_usersShareFocus; // 0x82D83058, set while they share it
extern uint32_t g_xuiInitFlags; // 0x82DA9070, XuiInit's flags; 1 leaves the keyboard's keys to text
extern void* g_sharedPressedControl;
extern void* g_userPressedControls[4];
void** XuiFocus_GetPressedControlSlot(uint8_t user);                                // 0x82A24528
int32_t XuiFocus_SetPressedControl(void* control, int32_t pressed, uint8_t user); // 0x82A24568
void XuiFocus_Forget(void* control);                                      // 0x82A24600
