#pragma once

#include <cstddef>
#include <cstdint>

struct Array;
struct D3DTexture;
struct XuiMessage;

// An image of a list item's column, 108 zeroed bytes on the Xbox: an asset's texture or a callback's.
struct ListItemImage
{
    int32_t kind; // 0x00, its kind: 0 an asset, 1 a callback
    void* asset;  // 0x04, the asset's data once it's loaded
    uint8_t unk08[4];
    D3DTexture* texture;                // 0x0C, what the callback gave
    D3DTexture* (*load)(void* context); // 0x10, the callback
    void* context;                      // 0x14, its context
    void (*release)(void* context);     // 0x18, hands back what the callback gave
    uint32_t assetId;                   // 0x1C, the asset
    char16_t textureName[32];           // 0x20, the texture's XUI name
    int32_t isLoaded;                   // 0x60, set once it's loaded
    int32_t loadCount;                  // 0x64, how many times it was loaded
    int32_t unk68;                      // 0x68
};

// A column of a list item, 300 bytes on the Xbox; offsets in comments are the Xbox's.
struct ListItemColumn
{
    char16_t text[128];   // 0x00, its text
    ListItemImage* image; // 0x100, its image
    int32_t colourStart;  // 0x104, cleared with a new text
    uint32_t textLength;  // 0x108, the text's length
    uint8_t unk10C[4];
    uint32_t colour;       // 0x110, a colour; the load-vehicle components list sets red with hasColour
    int32_t hasColour;     // 0x114, set to hand XUI colourStart with the text
    int32_t imageKind;     // 0x118, the image's kind: 0 an asset, 1 a callback
    uint32_t imageAssetId; // 0x11C, the image's asset
    D3DTexture* (*loadImage)(void* context); // 0x120, the image's callback
    void* imageContext;                  // 0x124, its context
    void (*releaseImage)(void* context); // 0x128, its release
};

struct XuiClassList;

// One of XuiClassList's items, 3024 bytes on the Xbox; offsets in comments are the Xbox's.
struct GameListItem
{
    XuiClassList* list;         // 0x00, its list
    int32_t index;              // 0x04, its index, -1 once deleted
    ListItemColumn columns[10]; // 0x08
    int32_t isChecked;          // 0xBC0, its check
    int32_t isEnabled;          // 0xBC4, set while it's enabled
    int32_t isFilled;           // 0xBC8, what vf10 gave once it filled the item
    void* userData;             // 0xBCC, the owning list's own data for the item
};

// Message 2015's data: the item and column whose text XUI wants.
struct XuiListTextData
{
    int32_t itemIndex;    // 0x00
    int32_t column;       // 0x04, the column
    int32_t isItem;       // 0x08
    const char16_t* text; // 0x0C, the text
    uint8_t unk10[0x10];
    int32_t runCount;    // 0x20, set with runs
    const int32_t* runs; // 0x24, the column's colourStart
};

// Message 2017's data: the item and column whose image XUI wants.
struct XuiListImageData
{
    int32_t itemIndex; // 0x00
    int32_t column;    // 0x04, the column
    int32_t unk08;
    void* unk0C;
    const char16_t* path;      // 0x10, the image's XUI name
};

// The game's list base on "XuiList" (vtable 0x821209F0), 28 bytes on the Xbox; offsets in comments are the Xbox's.
// The slots' arguments are XUI's message data; most default to doing nothing.
struct XuiClassList
{
    static void* operator new(size_t size) noexcept;
    static void operator delete(void* block);

    XuiClassList();                                     // 0x823B1D68
    virtual int32_t ObjectProc(XuiMessage* message);    // UIScene's 0x823AF840, HandleMessage
    virtual int32_t HandleMessage(XuiMessage* message); // 0x823B17E8
    virtual void vf2();                                 // 0x824E3AD0, at message 19, before it's filled
    virtual void vf3();                                 // 0x824E3AD0, at message 10, before it's emptied
    virtual void vf4();                                 // 0x824E3AD0, at message 0x08000001 while the app's active
    virtual void vf5(void* message);                    // 0x824E3AD0, the world message 0x08000004 carries
    virtual void vf6();                                 // 0x824E3AD0
    virtual void vf7();                                 // 0x824E3AD0
    virtual int32_t vf8(XuiListImageData* data, int32_t* handled); // 0x823B2340, message 2017
    virtual ~XuiClassList();                                 // 0x823B1E20, its deleting form 0x823B1DD0
    virtual int32_t vf10(int32_t index, GameListItem* item); // 0x826B9BC8, fills the item
    virtual void vf11(int32_t index, GameListItem* item);    // 0x824E3AD0, before the item goes
    virtual int32_t vf12();                                   // 0x826B9BC8, how many items to start with
    virtual void vf13(int32_t index);                         // 0x824E3AD0, once the item's check changed
    virtual void vf14(GameListItem* item, int32_t index, GameListItem* old,
                      int32_t oldIndex);              // 0x824E3AD0, once the current item changed
    virtual void vf15(int32_t index);                 // 0x824E3AD0, message 2008
    virtual void vf16();                              // 0x824E3AD0, message 0
    virtual void vf17(int32_t index);                 // 0x824E3AD0, message 2011
    virtual int32_t vf18(uint32_t key, uint8_t user); // 0x826B9BC8, message 0x08000003
    virtual int32_t vf19(uint32_t key, uint8_t user); // 0x826B9BC8, message 0x08000002
    virtual int32_t vf20();                           // 0x823B1E68, message 11
    virtual void vf21(void* oldFocus);                // 0x824E3AD0, once it has the focus
    virtual void vf22(void* newFocus);                // 0x824E3AD0, once it lost the focus

    GameListItem* Item(int32_t index) const;

    void* object;            // 0x04, its XUI object
    Array* listItems;        // 0x08, its items
    int32_t blocksInput;     // 0x0C, set to take messages 2008 and 2011 and drop presses
    int32_t isInserting;     // 0x10, set while Common_util_823B2130 inserts its items
    int32_t passesTriggers;  // 0x14, 1; while clear it takes keys 0x5806 and 0x5807
    int32_t isMovingCurrent; // 0x18, set while Common_util_823B2178 moves the current item
};

int32_t XuiClassList_vf1_helper(XuiClassList* list, const int32_t* data, int32_t* handled); // 0x821EED78
int32_t XuiClassList_UpdateItemImages(XuiClassList* list, XuiMessage* message); // 0x823B1EC8
int32_t XuiClassList_InsertItems(XuiClassList* list, const int32_t* data);      // 0x823B2390
int32_t XuiClassList_DeleteItems(XuiClassList* list, const int32_t* data);      // 0x823B2450
int32_t XuiClassList_vf1_helper_823B2580(XuiClassList* list, const int32_t* data,
                                          int32_t* handled);                                // 0x823B2580
// The current item, while its control is valid and shown; else nullptr.
GameListItem* Class82156DB0_util_823B2038(XuiClassList* list); // 0x823B2038
// Makes the nearest enabled item current from data[0] toward data[1]; whether there was one.
int32_t Common_util_823B2178(XuiClassList* list, const int32_t* data); // 0x823B2178

// Gives every item its index and clears the rest of it.
void GaragePartsDisplay_util_helper_823B20A8(XuiClassList* list); // 0x823B20A8

// Copies the text into the item's column, as wcscpy_s does, and notes its length.
void ListItem_SetText(GameListItem* item, int32_t column, const char16_t* text); // 0x823B2798
void ListItem_SetImageAsset(GameListItem* item, int32_t column, const uint32_t* asset); // 0x823B27F0
void ListItem_SetImageCallback(GameListItem* item, int32_t column, D3DTexture* (*load)(void* context),
                               void* context, void (*release)(void* context)); // 0x823B2848
// Makes the images its columns ask for and loads them.
void ListItem_LoadImages(GameListItem* item); // 0x823B28B0
void ListItem_ClearImage(void* list, GameListItem* item, int32_t column); // 0x823B29D8
void ListItemImage_LoadFromCallback(ListItemImage* image); // 0x823B2A28
void ListItemImage_Release(ListItemImage* image);          // 0x823B2AD8
// Sets the item's enabled state, and its control's while it's in view.
void Common_util_823B2730(GameListItem* item, int32_t enabled); // 0x823B2730
// Shows or hides the item control's visual's "tickIcon" or "dlcIcon".
void ListItem_ShowTickIcon(void* const* control, bool show); // 0x8256F908
void ListItem_ShowDlcIcon(void* const* control, bool show);  // 0x8256F968
// Tints the item control's "new_bg" and "new_bg_hl" with the RGBA colour; alpha scales their opacity.
void UsesStr_new_bg(void* const* control, uint32_t colour, float alpha); // 0x8256F9C8

// The XUI list messages the game sends; each returns XuiSendMessage's result unless said otherwise.
void Common_util_helper_823B1538(XuiMessage* message, int32_t* data, int32_t index); // 0x823B1538, XM 2008
int32_t Common_util_82570CA0(void* list, int32_t index);                // 0x82570CA0, makes the item current
int32_t Common_util_82570DF8(void* list, int32_t index);                // 0x82570DF8, and scrolls to it
int32_t Common_util_823B1758(void* list, int32_t index, int32_t count); // 0x823B1758, deletes items
uint32_t Common_util_823B1660(void* list);                              // 0x823B1660, the item count, 0 on failure
int32_t Common_util_823B2130(XuiClassList* list, int32_t count);        // 0x823B2130, inserts items at the top
// The current item, and its control through control; XM 2007.
int32_t Common_util_823B1600(void* list, void** control);         // 0x823B1600
int32_t MatchSearch_util_82570D48(void* list);                    // 0x82570D48, the top item or -1
void MatchSearch_util_helper(XuiMessage* message, int32_t* data); // 0x823B1588, XM 2010
// XM 2025: the item, then whether it's enabled.
void Class8214D590_util_helper(XuiMessage* message, int32_t* data, int32_t index, int32_t enabled); // 0x823B15C0
int32_t Class8214D590_util(void* list, int32_t index, int32_t enabled);  // 0x823B17A0

// Slot 1 of the lists that count their own items: message 2012's count of all items, else HandleMessage.
int32_t XuiClassList_vf1_wrapper(XuiClassList* list, XuiMessage* message); // 0x825CD220

extern void* g_xuiClassListClass;     // the XuiClassList_c class
extern void* g_xuiClassListBaseClass; // the XuiList class, with it
// The list behind the XUI object; the classes are looked up on first use.
XuiClassList* XuiClassList_c_FromHandle(void* object); // 0x8256A110