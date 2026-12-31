#pragma once

#include "xui/controls.h"

// XuiScrollEnd's instance, 12 bytes on the Xbox.
struct XuiScrollEndData
{
    void* object = nullptr; // 0x00
    uint32_t direction = 0; // 0x04, "Direction": 0 up, 1 down, 2 left, 3 right
    int32_t state = 0;      // 0x08, its state: 0 nothing more, 1 more, 2 scrolling
};

int32_t XuiList_Register();
int32_t XuiCommonList_Register();

// The parts of a list that list_layout.cpp has for list.cpp.

bool XuiList_IsRow(const XuiListData* list);
int32_t XuiList_LineLength(const XuiListData* list); // how many items one step of its scrolling moves by
bool XuiList_FixedWraps(const XuiListData* list);    // whether a list whose items stay in place goes round

void XuiList_GetItemAreaSize(XuiListData* list, float* width, float* height);
void XuiList_GetItemPlacement(XuiListData* list, int32_t index, float* size, Vec4* position);
int32_t XuiList_GetLastItemThatFits(XuiListData* list);
int32_t XuiList_GetItemSize(XuiListData* list, int32_t item, float* width, float* height);
int32_t XuiList_PlaceItemInView(XuiListData* list, int32_t index, void* item);
int32_t XuiList_CreateItem(XuiListData* list, int32_t index);
int32_t XuiList_CountItemsInView(XuiListData* list);
bool XuiList_IsCurrentInView(XuiListData* list);
bool XuiList_IsCurrentFirstInView(XuiListData* list); // whether the current item is the first in view
bool XuiList_IsCurrentLastInView(XuiListData* list); // and whether it's the last
bool XuiList_IsLastItemInView(XuiListData* list);
int32_t XuiList_UpdateMeasuredSizes(XuiListData* list, int32_t top, int32_t current);
int32_t XuiList_PlaceItemsWithOwnSizes(XuiListData* list, int32_t follow);
int32_t XuiList_PlaceItemsBySkinSize(XuiListData* list);
int32_t XuiList_GetLastTopItem(XuiListData* list);
// Places the items again when some can have a size of their own.
void XuiList_PlaceItems(XuiListData* list);
int32_t XuiList_FitItems(XuiListData* list, float width, float height, int32_t* count);
void XuiList_SetItemSizes(XuiListData* list, float skinWidth, float skinHeight);
void XuiList_StartSmoothScroll(XuiListData* list, int32_t state, int32_t target);
void XuiList_StepSmoothScroll(XuiListData* list);
bool XuiList_TrySmoothScroll(XuiListData* list, const XuiNavigateData* navigate);
