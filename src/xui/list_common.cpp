#include <algorithm>
#include <cstddef>
#include <iterator>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "game/ui.h"
#include "xui/controls.h"
#include "xui/list.h"

// XuiCommonList, a list that keeps its items itself; its properties can fill it with a line for each.

void* g_xuiCommonListClass = nullptr;

namespace
{
constexpr int32_t kAllItems = 0; // message 2012's counts
constexpr int32_t kCheckedItems = 2;
constexpr uint32_t kItemDisabled = 1;
constexpr uint32_t kItemChecked = 2;
constexpr std::u16string_view kLineEnd = u"\r\n";

using OptionalText = std::optional<std::u16string>;

struct XuiCommonListItem // four arrays on the Xbox
{
    OptionalText text;     // 0x10
    OptionalText image;    // 0x1C
    uint32_t flags = 0;    // 0x28, the flags above
    OptionalText path;     // 0x34, where a press goes to, as in XuiNavigationInfo
    int32_t stayVisible = 0;
    uint32_t source = 0;
    uint32_t destination = 0;
};

struct XuiCommonListFields
{
    void* object = nullptr;           // 0x00
    char16_t* itemsText = nullptr;    // 0x04, "ItemsText"
    char16_t* itemsImage = nullptr;   // 0x08, "ItemsImage"
    char16_t* itemsNavPath = nullptr; // 0x0C, "ItemsNavPath"
};

struct XuiCommonListData : XuiCommonListFields // 64 bytes on the Xbox
{
    std::vector<XuiCommonListItem> items;

    ~XuiCommonListData()
    {
        XuiFree(itemsText);
        XuiFree(itemsImage);
        XuiFree(itemsNavPath);
    }

    XuiCommonListItem* At(int32_t index)
    {
        return index >= 0 && static_cast<size_t>(index) < items.size() ? &items[static_cast<size_t>(index)] : nullptr;
    }
};

const char16_t* TextOf(const OptionalText& text)
{
    return text ? text->c_str() : nullptr;
}

void SetOptionalText(OptionalText* kept, const char16_t* text)
{
    if (text)
        *kept = std::u16string(text);
    else
        kept->reset();
}

// 0x82A43BA8. A last line without its line end is left out, as on the Xbox.
std::vector<std::u16string> XuiCommonList_SplitItemString(const char16_t* text)
{
    std::vector<std::u16string> lines;
    if (!text)
        return lines;
    std::u16string_view rest(text);
    for (size_t end = rest.find(kLineEnd); end != std::u16string_view::npos; end = rest.find(kLineEnd))
    {
        lines.emplace_back(rest.substr(0, end));
        rest.remove_prefix(end + kLineEnd.size());
    }
    return lines;
}

// 0x82A43C60. Gives the list as many items as the longest of the three properties has lines.
void XuiCommonList_UpdateItems(XuiCommonListData* list)
{
    const std::vector<std::u16string> texts = XuiCommonList_SplitItemString(list->itemsText);
    const std::vector<std::u16string> images = XuiCommonList_SplitItemString(list->itemsImage);
    const std::vector<std::u16string> paths = XuiCommonList_SplitItemString(list->itemsNavPath);
    void* const object = list->object;
    const auto had = static_cast<int32_t>(XuiList_GetItemCount(object));
    const auto count = static_cast<int32_t>(std::max({texts.size(), images.size(), paths.size()}));
    if (count > had)
        XuiList_InsertItems(object, had, count - had);
    else
        XuiList_DeleteItems(object, count, had - count);

    void* const outer = XuiGetOuter(object);
    XuiList_SetCurrentItem(outer, 0);
    if (!XuiList_GetCurrentItemAndControl(object, nullptr))
        XuiList_SetTopItem(outer, 0);

    const auto line = [](const std::vector<std::u16string>& lines, int32_t index) {
        return static_cast<size_t>(index) < lines.size() ? lines[static_cast<size_t>(index)].c_str() : nullptr;
    };
    for (int32_t i = 0; i < count; ++i)
        XuiCommonList_SetItemText(object, i, line(texts, i));
    for (int32_t i = 0; i < count; ++i)
        XuiCommonList_SetItemImage(object, i, line(images, i));
    for (int32_t i = 0; i < count; ++i)
        XuiControl_SetNavigationInfo(object, i, line(paths, i), 0, 0, 0);
}

int32_t CountItems(const XuiCommonListData* list, XuiMessage* message)
{
    auto* const pair = static_cast<int32_t*>(message->payload);
    if (pair[0] == kAllItems)
        pair[1] = static_cast<int32_t>(list->items.size());
    else if (pair[0] == kCheckedItems)
        pair[1] = static_cast<int32_t>(std::count_if(list->items.begin(), list->items.end(),
                                                     [](const auto& item) { return (item.flags & kItemChecked) != 0; }));
    else
        return 0; // the lists count the items in view
    message->isHandled = 1;
    return 0;
}

// The base list then makes or deletes the items' controls. The Xbox forgets the later items' paths when some go.
int32_t InsertOrDelete(XuiCommonListData* list, const XuiMessage* message)
{
    const auto* const pair = static_cast<const int32_t*>(message->payload);
    const int32_t index = pair[0];
    const int32_t count = pair[1];
    const auto size = static_cast<int32_t>(list->items.size());
    if (index < 0 || count <= 0 || index > size)
        return kXuiErrorArgument;
    const auto place = list->items.begin() + index;
    if (message->id == kXmInsertItems)
    {
        list->items.insert(place, static_cast<size_t>(count), XuiCommonListItem{});
        return 0;
    }
    if (count > size - index)
        return kXuiErrorArgument;
    list->items.erase(place, place + count);
    return 0;
}

// An item's flag: message 2019 gives the check and 2020 changes it, as 2024 and 2025 do for whether it's enabled.
int32_t AskOrSetFlag(XuiCommonListData* list, XuiMessage* message)
{
    auto* const pair = static_cast<int32_t*>(message->payload);
    const bool check = message->id == kXmGetItemCheck || message->id == kXmSetItemCheck;
    const bool ask = message->id == kXmGetItemCheck || message->id == kXmGetItemEnable;
    if (ask)
        message->isHandled = 1; // the other two go on to the list, which shows it
    XuiCommonListItem* const item = list->At(pair[0]);
    if (!item)
        return kXuiErrorArgument;
    const uint32_t flag = check ? kItemChecked : kItemDisabled;
    if (ask)
        pair[1] = ((item->flags & flag) != 0) == check;
    else if ((pair[1] != 0) == check)
        item->flags |= flag;
    else
        item->flags &= ~flag;
    return 0;
}

// Messages 2015 to 2018 with the item asked for; without one they're about the list itself.
int32_t OnItemContent(XuiCommonListData* list, XuiMessage* message)
{
    void* const data = message->payload;
    if (!static_cast<const int32_t*>(data)[2])
        return 0;
    message->isHandled = 1;
    if (message->id == kXmControlGetText)
        static_cast<XuiGetTextData*>(data)->pointSize = -1.0f;
    XuiCommonListItem* const item = list->At(*static_cast<const int32_t*>(data));
    if (!item)
        return kXuiErrorArgument;
    switch (message->id)
    {
    case kXmControlGetText:
        static_cast<XuiGetTextData*>(data)->text = TextOf(item->text);
        break;
    case kXmControlSetText:
        SetOptionalText(&item->text, static_cast<const XuiSetTextData*>(data)->text);
        break;
    case kXmControlGetImage:
        static_cast<XuiGetImageData*>(data)->path = TextOf(item->image);
        break;
    default:
        SetOptionalText(&item->image, static_cast<const XuiSetImageData*>(data)->path);
        break;
    }
    return 0;
}

int32_t OnNavigation(XuiCommonListData* list, XuiMessage* message)
{
    message->isHandled = 1;
    auto* const info = static_cast<XuiNavigationInfo*>(message->payload);
    XuiCommonListItem* const item = list->At(info->itemIndex);
    if (!item)
        return kXuiErrorArgument;
    if (message->id == kXmGetNavigationInfo)
    {
        info->path = TextOf(item->path);
        info->staysVisible = item->stayVisible;
        info->sourceTransition = item->source;
        info->destinationTransition = item->destination;
        return 0;
    }
    SetOptionalText(&item->path, info->path);
    item->stayVisible = info->staysVisible;
    item->source = info->sourceTransition;
    item->destination = info->destinationTransition;
    return 0;
}

// 0x82A43EA0
int32_t XuiCommonList_ProcessMessage(void*, XuiMessage* message, void* instance)
{
    auto* const list = static_cast<XuiCommonListData*>(instance);
    switch (message->id)
    {
    case kXmCountItems:
        return CountItems(list, message);
    case kXmInsertItems:
    case kXmDeleteItems:
        return InsertOrDelete(list, message);
    case kXmControlGetText:
    case kXmControlSetText:
    case kXmControlGetImage:
    case kXmControlSetImage:
        return OnItemContent(list, message);
    case kXmGetItemCheck:
    case kXmSetItemCheck:
    case kXmGetItemEnable:
    case kXmSetItemEnable:
        return AskOrSetFlag(list, message);
    case kXmGetNavigationInfo:
    case kXmSetNavigationInfo:
        return OnNavigation(list, message);
    default:
        return 0;
    }
}

// 0x82A16860, 0x82A168D8 and 0x82A16950
template <char16_t* XuiCommonListFields::*Text>
int32_t XuiCommonList_SetItems(uint32_t, void* object, const XUIElementPropVal* value)
{
    void* instance = nullptr;
    XuiCpp_InstanceFromHandle(object, &instance);
    auto* const list = static_cast<XuiCommonListData*>(instance);
    if (!list)
        return kXuiErrorArgument;
    const int32_t result = XuiSetStringProp(&(list->*Text), value);
    if (result < 0)
        return result;
    XuiCommonList_UpdateItems(list);
    return 0;
}
} // namespace

int32_t XuiCommonList_Register()
{
    using Fields = XuiCommonListFields;
    const void* const none = XuiDefault_EmptyString();
    static const XuiPropDef kProperties[] = {
        XuiMakeProp(u"ItemsText", kXuiValueString, offsetof(Fields, itemsText), none, 4,
                    XuiCommonList_SetItems<&XuiCommonListFields::itemsText>),
        XuiMakeProp(u"ItemsImage", kXuiValueString, offsetof(Fields, itemsImage), none, 0,
                    XuiCommonList_SetItems<&XuiCommonListFields::itemsImage>),
        XuiMakeProp(u"ItemsNavPath", kXuiValueString, offsetof(Fields, itemsNavPath), none, 0,
                    XuiCommonList_SetItems<&XuiCommonListFields::itemsNavPath>),
    };
    return XuiClass_Register(u"XuiCommonList", u"XuiList", XuiCommonList_ProcessMessage,
                             XuiInstance_Create<XuiCommonListData>, XuiInstance_Delete<XuiCommonListData>, kProperties,
                             static_cast<uint32_t>(std::size(kProperties)), &g_xuiCommonListClass);
}
