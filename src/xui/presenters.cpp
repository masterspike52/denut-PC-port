#include <algorithm>
#include <iterator>
#include <string_view>
#include <unordered_map>
#include <vector>

#include "xui/controls.h"
#include "xui/core.h"

// The elements a control's visual shows its text and images with, and the ones that show an image of their own.

void* g_xuiTextPresenterClass = nullptr;
void* g_xuiImagePresenterClass = nullptr;
void* g_xuiImageClass = nullptr;
void* g_xuiNineGridClass = nullptr;

namespace
{
constexpr uint32_t kFontStyles = 0xE; // the text styles a font is made for
constexpr uint32_t kDiscardDrawing = 1;
constexpr uint32_t kDiscardFonts = 4;
constexpr uint32_t kClampBrush = 0xA;

struct XuiTextPresenterData // 44 bytes on the Xbox
{
    void* object = nullptr;             // 0x00
    uint32_t textColour = 0xFF000000;   // 0x04, "TextColor"
    uint32_t shadowColour = 0x80000000; // 0x08, "DropShadowColor"
    float pointSize = 14.0f;            // 0x0C, "PointSize"
    char16_t* fontName = nullptr;       // 0x10, "Font"
    void* font = nullptr;               // 0x14, the font
    uint32_t textStyle = 16;            // 0x18, "TextStyle"
    int32_t lineSpacing = 0;            // 0x1C, "LineSpacingAdjust"
    float fontSize = -1.0f;             // 0x20, the font's size
    void* parentControl = nullptr;      // 0x24, the control it's in
    uint32_t association = 0;           // 0x28, "DataAssociation"
};

struct PresentedText
{
    const char16_t* text = nullptr;
    float size = 0.0f;
    uint32_t style = 0;
    float scroll = 0.0f;
    int32_t runCount = 0;
    const XuiTextRunData* runs = nullptr;
};

// XuiImage's and XuiImagePresenter's instance, 140 and 216 bytes on the Xbox.
struct XuiImageData
{
    void* object = nullptr;        // 0x00
    char16_t* imagePath = nullptr; // 0x04, "ImagePath"
    uint32_t sizeMode = 0;         // 0x08, "SizeMode", the bits below
    bool needsPlacement = false;   // 0x0C, set when the image has to be placed again
    float imageRect[4] = {};       // 0x10, where the image goes
    float objectScale[3] = {};     // 0x60, the scale of the object shown
    Vec4 objectPosition{};         // 0x6C, and its position
    uint32_t shownKind = 0;        // 0x78, what's shown
    uint32_t source = 1;           // 0x7C, where it's from
    uint32_t brushFlags = 0;       // 0x84, "BrushFlags"
    void* image = nullptr;         // 0x88, the brush or object
    void* parentControl = nullptr; // 0x8C, a presenter's control
    uint32_t association = 0;      // 0x90, "DataAssociation"
    Matrix44 brushMatrix = Matrix44_Scaling(1.0f, 1.0f, 1.0f); // 0x98, a presenter's brush matrix, transposed
};
constexpr uint32_t kShowsNothing = 0; // shownKind
constexpr uint32_t kShowsBrush = 1;
constexpr uint32_t kShowsObject = 2;
constexpr uint32_t kFromNothing = 1; // source
constexpr uint32_t kFromPath = 2;
constexpr uint32_t kFromObject = 3;
constexpr uint32_t kFromBrush = 4;
constexpr uint32_t kSizeElement = 1; // the element gets the image's size
constexpr uint32_t kSizeCenter = 2;
constexpr uint32_t kSizeStretch = 4;
constexpr uint32_t kSizeAspect = 8;
constexpr uint32_t kSizeAspectCenter = 0x10;

struct XuiNineGridData // 484 bytes on the Xbox
{
    void* object = nullptr;              // 0x00
    uint32_t flags = kGridMoved;         // 0x04, the flags below
    char16_t* textureFileName = nullptr; // 0x08, "TextureFileName"
    uint32_t leftOffset = 0;             // 0x0C, "LeftOffset"
    uint32_t topOffset = 0;              // 0x10, "TopOffset"
    uint32_t rightOffset = 0;            // 0x14, "RightOffset"
    uint32_t bottomOffset = 0;           // 0x18, "BottomOffset"
    void* brush = nullptr;               // 0x1C, its brush
    uint32_t hidesCenter = 0;            // 0x20, "NoCenter"
    XuiTexturedVertex vertices[28] = {}; // 0x24, a triangle strip

    static constexpr uint32_t kGridNoTexture = 1;
    static constexpr uint32_t kGridMoved = 2;
};

bool HasText(const char16_t* text)
{
    return text && *text;
}

template <typename Data>
Data* InstanceOf(void* object)
{
    void* instance = nullptr;
    XuiCpp_InstanceFromHandle(object, &instance);
    return static_cast<Data*>(instance);
}

// Text presenter.

// 0x82A32BA8. Asks the control for the text; the presenter's own style and size are where the answer starts.
int32_t XuiTextPresenter_ObjectProc_helper_82A32BA8(XuiTextPresenterData* presenter, PresentedText* shown)
{
    shown->style = presenter->textStyle;
    if (!presenter->parentControl)
        presenter->parentControl = XuiHtmlPresenter_ParentControl(presenter->object);
    if (!presenter->parentControl)
    {
        shown->size = presenter->pointSize;
        return 0;
    }
    XuiMessage message{};
    XuiGetTextData data{};
    XuiMsgInit_XM_CONTROL_GET_TEXT(&message, &data, 0, static_cast<int32_t>(presenter->association), 0);
    data.forDisplay = 1;
    data.style = presenter->textStyle;
    const int32_t result = XuiSendMessage(presenter->parentControl, &message);
    if (result < 0)
        return result;
    shown->text = data.text;
    shown->size = data.pointSize == -1.0f ? presenter->pointSize : data.pointSize;
    shown->scroll = data.scroll;
    shown->style = data.style;
    if (!data.runCount && !data.runs)
        return 0;

    // Runs have to follow each other without overlapping.
    if (!data.text || !data.runCount || !data.runs)
        return kXuiErrorArgument;
    for (int32_t i = 0; i < data.runCount; ++i)
    {
        if (data.runs[i].last < data.runs[i].first
            || (i < data.runCount - 1 && data.runs[i + 1].first <= data.runs[i].last))
            return kXuiErrorArgument;
    }
    shown->runCount = data.runCount;
    shown->runs = data.runs;
    return 0;
}

// Inlined twice in 0x82A32D78: makes the font again when the text needs another.
int32_t PrepareFont(XuiTextPresenterData* presenter, const PresentedText& shown)
{
    if (presenter->font && presenter->fontSize == shown.size && !((presenter->textStyle ^ shown.style) & kFontStyles))
        return 0;
    if (!HasText(shown.text))
        return 0;
    presenter->fontSize = shown.size;
    presenter->textStyle = (presenter->textStyle & ~kFontStyles) | (shown.style & kFontStyles);
    void* font = nullptr;
    const int32_t result = XuiCreateFont(presenter->fontName, shown.size, presenter->textStyle, 0, &font);
    if (result < 0)
        return result;
    if (presenter->font)
        XuiReleaseFont(presenter->font);
    presenter->font = font;
    return 0;
}

// Port-only: the brushes behind runs, one for each colour used so far; there are only a few.
void* BackgroundBrush(uint32_t colour)
{
    static std::unordered_map<uint32_t, void*> brushes;
    if (!colour)
        return nullptr;
    void*& brush = brushes[colour];
    if (!brush)
        Class820683B0_Create(colour, &brush);
    return brush;
}

int32_t DrawPresentedText(XuiTextPresenterData* presenter, XuiRenderData* data)
{
    PresentedText shown;
    const int32_t result = XuiTextPresenter_ObjectProc_helper_82A32BA8(presenter, &shown);
    if (result < 0)
        return result;
    PrepareFont(presenter, shown);
    if (!presenter->font || !HasText(shown.text))
        return 0;
    std::vector<XuiTextRun> runs(static_cast<size_t>(shown.runCount));
    for (size_t i = 0; i < runs.size(); ++i)
        runs[i] = {shown.runs[i].first, shown.runs[i].last, BackgroundBrush(shown.runs[i].backgroundColour),
                   shown.runs[i].colour};
    const XuiTextStyle style{presenter->textColour, presenter->shadowColour, presenter->font, presenter->lineSpacing};
    return XuiText_util_82A32400(&style, presenter->object, shown.text, shown.style, shown.scroll, shown.runCount,
                                 runs.empty() ? nullptr : runs.data(), data);
}

// 0x82A32D78
int32_t XuiTextPresenter_ProcessMessage(void*, XuiMessage* message, void* instance)
{
    auto* const presenter = static_cast<XuiTextPresenterData*>(instance);
    switch (message->id)
    {
    case kXmRender:
        message->isHandled = 1;
        return DrawPresentedText(presenter, static_cast<XuiRenderData*>(message->payload));
    case kXmParentChanged:
        presenter->parentControl = nullptr;
        break;
    case kXmDiscardResources:
        if ((*static_cast<const uint32_t*>(message->payload) & kDiscardFonts) && presenter->font)
        {
            XuiReleaseFont(presenter->font);
            presenter->font = nullptr;
        }
        break;
    case kXmInitResources:
    {
        PresentedText shown;
        const int32_t result = XuiTextPresenter_ObjectProc_helper_82A32BA8(presenter, &shown);
        return result < 0 ? result : PrepareFont(presenter, shown);
    }
    default:
        break;
    }
    return 0;
}

int32_t XuiTextPresenter_DestroyInstance(void* instance)
{
    if (auto* const presenter = static_cast<XuiTextPresenterData*>(instance))
    {
        XuiFree(presenter->fontName);
        if (presenter->font)
            XuiReleaseFont(presenter->font);
    }
    return XuiInstance_Delete<XuiTextPresenterData>(instance);
}

// Inlined in the three setters below: with a font already made, a new one takes its place before the value changes.
int32_t ReplaceFont(XuiTextPresenterData* presenter, const char16_t* name, float size, uint32_t style)
{
    if (!presenter->font)
        return 0;
    void* font = nullptr;
    const int32_t result = XuiCreateFont(name, size, style, 0, &font);
    if (result < 0)
        return result;
    XuiReleaseFont(presenter->font);
    presenter->font = font;
    return 0;
}

// 0x82A15CF0
int32_t XuiText_SetPointSize(uint32_t, void* object, const XUIElementPropVal* value)
{
    auto* const presenter = InstanceOf<XuiTextPresenterData>(object);
    if (!presenter || value->type != kXuiValueFloat)
        return kXuiErrorArgument;
    const float size = XuiValue_Float(value);
    const int32_t result = ReplaceFont(presenter, presenter->fontName, size, presenter->textStyle);
    if (result >= 0)
        presenter->pointSize = size;
    return result;
}

// 0x82A15C90
int32_t XuiText_SetFont(uint32_t, void* object, const XUIElementPropVal* value)
{
    auto* const presenter = InstanceOf<XuiTextPresenterData>(object);
    if (!presenter || value->type != kXuiValueString)
        return kXuiErrorArgument;
    const char16_t* const name = XuiValue_String(value);
    const int32_t result = ReplaceFont(presenter, name, presenter->pointSize, presenter->textStyle);
    return result < 0 ? result : XuiClass_XuiCopyString(&presenter->fontName, name);
}

// 0x82A14640
int32_t XuiText_util(XuiTextPresenterData* presenter, uint32_t style)
{
    if ((presenter->textStyle ^ style) & kFontStyles)
    {
        const int32_t result = ReplaceFont(presenter, presenter->fontName, presenter->pointSize, style);
        if (result < 0)
            return result;
    }
    presenter->textStyle = style;
    return 0;
}

// 0x82A15D50
int32_t XuiText_SetTextStyle(uint32_t, void* object, const XUIElementPropVal* value)
{
    auto* const presenter = InstanceOf<XuiTextPresenterData>(object);
    if (!presenter || value->type != kXuiValueUnsigned)
        return kXuiErrorArgument;
    return XuiText_util(presenter, XuiValue_Number(value));
}

XuiTextPresenterData* PresenterOf(void* element)
{
    return static_cast<XuiTextPresenterData*>(XuiObject_XuiGetInstance(element, g_xuiTextPresenterClass));
}

// Images.

// 0x82A2E738
void XuiImage_ReleaseBrush(XuiImageData* image)
{
    if (image->shownKind == kShowsBrush && image->image)
    {
        if (image->source != kFromBrush)
            XuiBrush_Delete(image->image);
        image->image = nullptr;
    }
    else if (image->shownKind == kShowsObject && image->image)
    {
        XuiElementUnlink(image->image);
        if (image->source != kFromObject)
            XuiDestroyObject(image->image);
        image->image = nullptr;
    }
    image->shownKind = kShowsNothing;
    image->source = kFromNothing;
}

// 0x82A2E7D8. Shows the object as a child of the element.
void XuiImagePresenter_util(XuiImageData* image, void* object)
{
    image->image = object;
    XuiElementGetPosition(object, &image->objectPosition);
    MultiPlayerCollectPoints_util(object, image->objectScale);
    XuiElementAddChild(image->object, object);
    image->shownKind = kShowsObject;
}

// 0x82A34F78. A path to a .xu* file shows the objects in it, any other a texture; it's relative to the base element's.
int32_t XuiImageSource_Load(XuiImageData* image, void* base, const char16_t* path)
{
    char16_t* locator = nullptr;
    int32_t result = XuiImage_ComposePath(&locator, base, path);
    if (result < 0)
        return result;
    const std::u16string_view name = locator ? locator : u"";
    const auto isXur = [&name] {
        if (name.size() <= 4)
            return false;
        const std::u16string_view end = name.substr(name.size() - 4);
        return end[0] == u'.' && (end[1] | 0x20) == u'x' && (end[2] | 0x20) == u'u';
    };
    if (isXur())
    {
        void* object = nullptr;
        result = XuiLoadFromXur(locator, &object, 1, 0);
        if (result >= 0)
            XuiImagePresenter_util(image, object);
    }
    else
    {
        result = XuiTexture_Create(locator, &image->image);
        if (result >= 0)
            image->shownKind = kShowsBrush;
    }
    XuiFree(locator);
    return result;
}

// 0x82A35048. Where the brush goes in the element, and the matrix that makes that place the whole texture.
void XuiImagePresenter_util_82A35048(void* element, uint32_t sizeMode, void* brush, float* rect, Matrix44* matrix)
{
    float width = 0.0f;
    float height = 0.0f;
    uint32_t brushWidth = 0;
    uint32_t brushHeight = 0;
    XuiElementGetBounds(element, &width, &height);
    XuiNineGrid_util(brush, &brushWidth, &brushHeight);
    *matrix = Matrix44_Scaling(1.0f, 1.0f, 1.0f);
    if (width == 0.0f || height == 0.0f || !brushWidth || !brushHeight)
        return;

    const auto textureWidth = static_cast<float>(brushWidth);
    const auto textureHeight = static_cast<float>(brushHeight);
    float left = 0.0f;
    float top = 0.0f;
    float shownWidth = textureWidth;
    float shownHeight = textureHeight;
    if (sizeMode & kSizeElement)
    {
        XuiElementSetBounds(element, textureWidth, textureHeight);
        width = textureWidth;
        height = textureHeight;
    }
    else if (sizeMode & kSizeCenter)
    {
        left = (width - textureWidth) * 0.5f;
        top = (height - textureHeight) * 0.5f;
    }
    else if (sizeMode & kSizeStretch)
    {
        shownWidth = width;
        shownHeight = height;
    }
    else if (sizeMode & (kSizeAspect | kSizeAspectCenter))
    {
        const bool center = (sizeMode & kSizeAspectCenter) != 0;
        if (textureWidth / textureHeight > width / height)
        {
            shownWidth = width;
            shownHeight = width / textureWidth * textureHeight;
            if (center)
                top = (height - shownHeight) * 0.5f;
        }
        else
        {
            shownHeight = height;
            shownWidth = height / textureHeight * textureWidth;
            if (center)
                left = (width - shownWidth) * 0.5f;
        }
    }
    // An image bigger than the element is cut to it.
    rect[0] = std::max(left, 0.0f);
    rect[1] = std::max(top, 0.0f);
    rect[2] = std::min(left + shownWidth, width);
    rect[3] = std::min(top + shownHeight, height);
    *matrix = Matrix44_Scaling(1.0f / shownWidth, 1.0f / shownHeight, 1.0f);
    matrix->r[3].x = -left / shownWidth;
    matrix->r[3].y = -top / shownHeight;
}

// 0x82A354B8. The same for an object, which gets a scale and a position.
void XuiImage_util_helper_82A354B8(XuiImageData* image)
{
    if (!image->needsPlacement)
        return;
    image->needsPlacement = false;
    if (!image->image)
        return;
    float width = 0.0f;
    float height = 0.0f;
    float objectWidth = 0.0f;
    float objectHeight = 0.0f;
    XuiElementGetBounds(image->object, &width, &height);
    XuiElementGetBounds(image->image, &objectWidth, &objectHeight);
    float scale[3] = {1.0f, 1.0f, 1.0f};
    float left = 0.0f;
    float top = 0.0f;
    if (image->sizeMode & kSizeElement)
    {
        XuiElementSetBounds(image->object, objectWidth, objectHeight);
    }
    else if (image->sizeMode & kSizeCenter)
    {
        left = (width - objectWidth) * 0.5f;
        top = (height - objectHeight) * 0.5f;
    }
    else if (image->sizeMode & kSizeStretch)
    {
        scale[0] = objectWidth != 0.0f ? width / objectWidth : 1.0f;
        scale[1] = objectHeight != 0.0f ? height / objectHeight : 1.0f;
    }
    else if (image->sizeMode & kSizeAspect)
    {
        scale[0] = objectWidth != 0.0f ? width / objectWidth : 1.0f;
        scale[1] = scale[0];
    }
    scale[0] *= image->objectScale[0];
    scale[1] *= image->objectScale[1];
    scale[2] = image->objectScale[2];
    const Vec4 position{image->objectPosition.x + left, image->objectPosition.y + top, image->objectPosition.z, 0.0f};
    XuiElementSetScale(image->image, scale);
    XuiElement_SetPositionFromHandle(image->image, &position);
}

// 0x821DA6B0. An object draws itself, as it's a child.
void XuiImage_util(XuiImageData* image, XuiMessage* message)
{
    if (image->shownKind == kShowsObject)
    {
        XuiImage_util_helper_82A354B8(image);
        return;
    }
    if (image->shownKind != kShowsBrush)
        return;
    auto* const data = static_cast<XuiRenderData*>(message->payload);
    void* const dc = data->deviceContext;
    message->isHandled = 1;
    XuiRenderSavedState saved{};
    Common_util_8223F9D8(image->object, data, &saved);
    if (image->image)
    {
        if (image->needsPlacement)
        {
            Matrix44 matrix;
            XuiImagePresenter_util_82A35048(image->object, image->sizeMode, image->image, image->imageRect, &matrix);
            XuiFigure_util_822709B8(image->image, &matrix);
            image->needsPlacement = false;
        }
        ComObject_CallVf8(dc, image->image, image->brushFlags | kClampBrush);
        ComObject_CallVf10(dc, image->imageRect);
    }
    XuiImagePresenter_Forward8222AFF8(image->object, data, &saved);
}

// 0x821DA1E8
int32_t XuiImage_LoadIfNeeded(XuiImageData* image)
{
    if (!image->imagePath || image->source != kFromNothing)
        return 0;
    XuiImage_ReleaseBrush(image);
    const int32_t result = XuiImageSource_Load(image, image->object, image->imagePath);
    if (result < 0)
        return result;
    image->source = kFromPath;
    image->needsPlacement = true;
    return 0;
}

void DiscardDrawing(XuiImageData* image, const XuiMessage* message)
{
    if (!(*static_cast<const uint32_t*>(message->payload) & kDiscardDrawing) || image->shownKind != kShowsBrush)
        return;
    XuiImage_ReleaseBrush(image);
    image->needsPlacement = true;
}

// 0x821DA430
int32_t XuiImage_ObjectProc(void*, XuiMessage* message, void* instance)
{
    auto* const image = static_cast<XuiImageData*>(instance);
    switch (message->id)
    {
    case kXmRender:
    {
        const int32_t result = XuiImage_LoadIfNeeded(image);
        if (result < 0)
            return result;
        XuiImage_util(image, message);
        break;
    }
    case kXmSize:
        image->needsPlacement = true;
        break;
    case kXm33:
        message->isHandled = 1;
        static_cast<XuiChildSavingData*>(message->payload)->answer = 1;
        break;
    case kXmDiscardResources:
        DiscardDrawing(image, message);
        break;
    case kXmInitResources:
        XuiImage_LoadIfNeeded(image);
        message->isHandled = 1;
        break;
    default:
        break;
    }
    return 0;
}

// 0x8224AA78. Asks the control for the image, and shows it when it's another than before.
int32_t XuiImagePresenter_ObjectProc_helper_8224AA78(XuiImageData* image)
{
    if (!image->parentControl)
        image->parentControl = XuiHtmlPresenter_ParentControl(image->object);
    if (!image->parentControl)
        return 0;
    XuiMessage message{};
    XuiGetImageData data{};
    XuiMsgInit_XM_CONTROL_GET_IMAGE(&message, &data, 0, static_cast<int32_t>(image->association), 0);
    int32_t result = XuiSendMessage(image->parentControl, &message);
    if (result < 0)
        return result;
    uint32_t from = kFromNothing;
    if (data.brush)
        from = kFromBrush;
    else if (data.path)
        from = kFromPath;
    else if (data.imageObject)
        from = kFromObject;

    bool same = !data.needsReload && from == image->source;
    if (from == kFromObject)
        same = same && data.imageObject == image->image;
    else if (from == kFromBrush)
        same = same && data.brush == image->image;
    else if (from == kFromPath)
        same = same && image->imagePath && std::u16string_view(image->imagePath) == data.path;
    if (from == kFromBrush)
        image->needsPlacement = true; // the brush's texture can be another, which the Xbox compares
    if (same)
        return 0;

    XuiImage_ReleaseBrush(image);
    if (from == kFromBrush)
    {
        image->image = data.brush;
        image->shownKind = kShowsBrush;
    }
    else if (from == kFromPath)
    {
        result = XuiImageSource_Load(image, image->parentControl, data.path);
        if (result < 0)
            return result;
        XuiClass_XuiCopyString(&image->imagePath, data.path);
    }
    else if (from == kFromObject)
    {
        XuiImagePresenter_util(image, data.imageObject);
    }
    image->source = from;
    image->needsPlacement = true;
    return 0;
}

// 0x8224AC20
int32_t XuiImagePresenter_ObjectProc(void*, XuiMessage* message, void* instance)
{
    auto* const image = static_cast<XuiImageData*>(instance);
    switch (message->id)
    {
    case kXmRender:
    {
        const int32_t result = XuiImagePresenter_ObjectProc_helper_8224AA78(image);
        if (result < 0)
            return result;
        if (image->shownKind != kShowsBrush)
        {
            XuiImage_util(image, message);
            break;
        }
        // The brush can be shown by others too, so it's drawn with a matrix of the presenter's.
        auto* const data = static_cast<XuiRenderData*>(message->payload);
        void* const dc = data->deviceContext;
        message->isHandled = 1;
        XuiRenderSavedState saved{};
        Common_util_8223F9D8(image->object, data, &saved);
        if (image->image)
        {
            if (image->needsPlacement)
            {
                Matrix44 matrix;
                XuiImagePresenter_util_82A35048(image->object, image->sizeMode, image->image, image->imageRect, &matrix);
                image->brushMatrix = Matrix44_Transpose(matrix);
                image->needsPlacement = false;
            }
            ComObject_CallVf9(dc, image->image, image->brushFlags | kClampBrush, &image->brushMatrix);
            ComObject_CallVf10(dc, image->imageRect);
        }
        XuiImagePresenter_Forward8222AFF8(image->object, data, &saved);
        break;
    }
    case kXmDestroy:
        XuiImage_ReleaseBrush(image);
        break;
    case kXmSize:
        image->needsPlacement = true;
        break;
    case kXmDiscardResources:
        DiscardDrawing(image, message);
        break;
    case kXmInitResources:
        return XuiImagePresenter_ObjectProc_helper_8224AA78(image);
    default:
        break;
    }
    return 0;
}

// 0x82A1C418
int32_t XuiImage_CreateInstance(void* object, void** instance)
{
    XuiElementData* const element = XuiElement_FromHandle(object);
    if (!element)
        return kXuiErrorNoElement;
    const int32_t result = XuiInstance_Create<XuiImageData>(object, instance);
    if (result >= 0)
        element->flags |= kElementOwnTimelines;
    return result;
}

// 0x82A1C4C8
int32_t XuiImagePresenter_DestroyInstance(void* instance)
{
    if (auto* const image = static_cast<XuiImageData*>(instance))
    {
        XuiImage_ReleaseBrush(image);
        XuiFree(image->imagePath);
    }
    return XuiInstance_Delete<XuiImageData>(instance);
}

// 0x82A17338
int32_t XuiImage_SetSizeMode(uint32_t, void* object, const XUIElementPropVal* value)
{
    auto* const image = InstanceOf<XuiImageData>(object);
    if (!image || value->type != kXuiValueUnsigned)
        return kXuiErrorArgument;
    image->needsPlacement = true;
    image->sizeMode = XuiValue_Number(value);
    return 0;
}

// 0x82A173A0
int32_t XuiImage_SetPath(XuiImageData* image, const char16_t* path)
{
    if (!path && !image->imagePath)
        return 0;
    if (path && image->imagePath && std::u16string_view(path) == image->imagePath)
        return 0;
    image->needsPlacement = true;
    XuiImage_ReleaseBrush(image);
    return XuiClass_XuiCopyString(&image->imagePath, path);
}

// 0x82A1B190
int32_t XuiImage_SetImagePath(uint32_t, void* object, const XUIElementPropVal* value)
{
    auto* const image = InstanceOf<XuiImageData>(object);
    if (!image || value->type != kXuiValueString)
        return kXuiErrorArgument;
    return XuiImage_SetPath(image, XuiValue_String(value));
}

// Nine grid: a texture whose corners keep their size, whose edges stretch along the element and whose centre fills it.

// 0x82A35F00 and 0x82A3ADD0. The strip goes along the three rows of cells; without the centre around it.
void XuiNineGrid_ObjectProc_helper_82A35F00(XuiNineGridData* grid)
{
    grid->flags &= ~XuiNineGridData::kGridMoved;
    float width = 0.0f;
    float height = 0.0f;
    uint32_t brushWidth = 0;
    uint32_t brushHeight = 0;
    XuiElementGetBounds(grid->object, &width, &height);
    XuiNineGrid_util(grid->brush, &brushWidth, &brushHeight);
    if (!brushWidth || !brushHeight)
        return;
    const auto left = static_cast<float>(grid->leftOffset);
    const auto top = static_cast<float>(grid->topOffset);
    const auto right = static_cast<float>(grid->rightOffset);
    const auto bottom = static_cast<float>(grid->bottomOffset);
    const auto textureWidth = static_cast<float>(brushWidth);
    const auto textureHeight = static_cast<float>(brushHeight);
    const float x[4] = {0.0f, left, width - right, width};
    const float y[4] = {0.0f, top, height - bottom, height};
    const float u[4] = {0.0f, left / textureWidth, 1.0f - right / textureWidth, 1.0f};
    const float v[4] = {0.0f, top / textureHeight, 1.0f - bottom / textureHeight, 1.0f};

    // Each corner's column and row; those given twice turn the strip around.
    static constexpr uint8_t kWithCenter[][2] = {
        {0, 1}, {0, 0}, {1, 1}, {1, 0}, {2, 1}, {2, 0}, {3, 1}, {3, 0}, {3, 1}, {3, 2}, {2, 1}, {2, 2}, {1, 1},
        {1, 2}, {0, 1}, {0, 2}, {0, 2}, {0, 2}, {0, 3}, {1, 2}, {1, 3}, {2, 2}, {2, 3}, {3, 2}, {3, 3}};
    static constexpr uint8_t kWithoutCenter[][2] = {
        {0, 1}, {0, 0}, {1, 1}, {1, 0}, {2, 1}, {2, 0}, {3, 1}, {3, 0}, {3, 1}, {3, 2}, {2, 1}, {2, 2}, {2, 1}, {2, 1},
        {1, 1}, {1, 1}, {1, 2}, {0, 1}, {0, 2}, {0, 2}, {0, 2}, {0, 3}, {1, 2}, {1, 3}, {2, 2}, {2, 3}, {3, 2}, {3, 3}};
    const uint8_t(*const corners)[2] = grid->hidesCenter ? kWithoutCenter : kWithCenter;
    const size_t count = grid->hidesCenter ? std::size(kWithoutCenter) : std::size(kWithCenter);
    for (size_t i = 0; i < count; ++i)
        grid->vertices[i] = {x[corners[i][0]], y[corners[i][1]], u[corners[i][0]], v[corners[i][1]]};
}

// 0x82A362E0
int32_t XuiNineGrid_LoadTexture(XuiNineGridData* grid)
{
    grid->flags &= ~XuiNineGridData::kGridNoTexture;
    if (grid->brush)
        XuiBrush_Delete(grid->brush);
    grid->brush = nullptr;
    char16_t* locator = nullptr;
    int32_t result = XuiImage_ComposePath(&locator, grid->object, grid->textureFileName);
    if (result < 0)
        return result;
    result = XuiTexture_Create(locator, &grid->brush);
    XuiFree(locator);
    return result;
}

void DrawNineGrid(XuiNineGridData* grid, XuiRenderData* data)
{
    if (grid->flags & XuiNineGridData::kGridNoTexture)
        XuiNineGrid_LoadTexture(grid);
    if (!grid->brush)
        return;
    if (grid->flags & XuiNineGridData::kGridMoved)
        XuiNineGrid_ObjectProc_helper_82A35F00(grid);
    void* const dc = data->deviceContext;
    const uint32_t vertices = grid->hidesCenter ? 28 : 25;
    XuiRenderSavedState saved{};
    Common_util_8223F9D8(grid->object, data, &saved);
    ComObject_CallVf8(dc, grid->brush, kClampBrush);
    Common_util_82A534C8(dc, 1, vertices - 2, grid->vertices, vertices);
    XuiImagePresenter_Forward8222AFF8(grid->object, data, &saved);
}

// 0x82A3B148
int32_t XuiNineGrid_ProcessMessage(void*, XuiMessage* message, void* instance)
{
    auto* const grid = static_cast<XuiNineGridData*>(instance);
    switch (message->id)
    {
    case kXmRender:
        message->isHandled = 1;
        DrawNineGrid(grid, static_cast<XuiRenderData*>(message->payload));
        break;
    case kXmSize:
        if (grid->brush && !(grid->flags & XuiNineGridData::kGridNoTexture))
            XuiNineGrid_ObjectProc_helper_82A35F00(grid);
        message->isHandled = 1;
        break;
    case kXmDiscardResources:
        if (!grid->brush)
            break;
        XuiBrush_Delete(grid->brush);
        grid->brush = nullptr;
        grid->flags |= XuiNineGridData::kGridNoTexture;
        break;
    case kXmInitResources:
    {
        const int32_t result = XuiNineGrid_LoadTexture(grid);
        if (result < 0)
            return result;
        XuiNineGrid_ObjectProc_helper_82A35F00(grid);
        break;
    }
    default:
        break;
    }
    return 0;
}

// 0x82A194F0
int32_t XuiNineGrid_DestroyInstance(void* instance)
{
    if (auto* const grid = static_cast<XuiNineGridData*>(instance))
    {
        XuiFree(grid->textureFileName);
        if (grid->brush)
            XuiBrush_Delete(grid->brush);
    }
    return XuiInstance_Delete<XuiNineGridData>(instance);
}

// 0x82A17500
int32_t XuiNineGrid_SetTextureFileName(uint32_t, void* object, const XUIElementPropVal* value)
{
    auto* const grid = InstanceOf<XuiNineGridData>(object);
    if (!grid)
        return kXuiErrorArgument;
    grid->flags |= XuiNineGridData::kGridNoTexture;
    return XuiSetStringProp(&grid->textureFileName, value);
}

// 0x82A17570, which 0x82A175E0, 0x82A175E8, 0x82A175F0 and 0x82A175F8 give the offset's place.
template <uint32_t XuiNineGridData::*Offset, uint32_t Type>
int32_t XuiNineGrid_SetOffset(uint32_t, void* object, const XUIElementPropVal* value)
{
    auto* const grid = InstanceOf<XuiNineGridData>(object);
    if (!grid || value->type != Type)
        return kXuiErrorArgument;
    grid->*Offset = XuiValue_Number(value);
    grid->flags |= XuiNineGridData::kGridMoved;
    return 0;
}

// 0x82A17190
int32_t XuiImage_SetBrushFlags(uint32_t, void* object, const XUIElementPropVal* value)
{
    auto* const image = InstanceOf<XuiImageData>(object);
    if (!image || value->type != kXuiValueUnsigned)
        return kXuiErrorArgument;
    image->brushFlags = XuiValue_Number(value);
    return 0;
}
} // namespace

// 0x82A24A98
void* XuiTextPresenter_GetFont(void* element)
{
    XuiTextPresenterData* const presenter = PresenterOf(element);
    if (!presenter)
        return nullptr;
    if (!presenter->font)
        XuiCreateFont(presenter->fontName, presenter->pointSize, presenter->textStyle, 0, &presenter->font);
    return presenter->font;
}

// 0x82A24B58
uint32_t XuiTextPresenter_GetTextStyle(void* element)
{
    const XuiTextPresenterData* const presenter = PresenterOf(element);
    return presenter ? presenter->textStyle : 0;
}

// 0x82A24B00
int32_t XuiTextPresenter_SetTextStyle(void* element, uint32_t style)
{
    XuiTextPresenterData* const presenter = PresenterOf(element);
    if (!presenter)
        return kXuiErrorNoElement;
    XuiText_util(presenter, style);
    return 0;
}

// 0x82A24B90
int32_t XuiObject_XuiGetInstance_wrapper_82A24B90(void* element)
{
    const XuiTextPresenterData* const presenter = PresenterOf(element);
    return presenter ? presenter->lineSpacing : 0;
}

// 0x82A25808
void Common_util_82A25808(void* element, const char16_t* path)
{
    if (auto* const image = static_cast<XuiImageData*>(XuiObject_XuiGetInstance(element, g_xuiImageClass)))
        XuiImage_SetPath(image, path);
}

int32_t XuiPresenters_Register()
{
    using Text = XuiTextPresenterData;
    using Image = XuiImageData;
    using Grid = XuiNineGridData;
    const void* const zero = XuiDefault_Unsigned(0);
    const void* const none = XuiDefault_EmptyString();
    static const XuiPropDef kText[] = {
        XuiMakeProp(u"TextColor", kXuiValueColor, offsetof(Text, textColour), XuiDefault_Color(0xFF000000)),
        XuiMakeProp(u"DropShadowColor", kXuiValueColor, offsetof(Text, shadowColour), XuiDefault_Color(0x80000000)),
        XuiMakeProp(u"PointSize", kXuiValueFloat, offsetof(Text, pointSize), XuiDefault_Float(14.0f), 0xC,
                    XuiText_SetPointSize),
        XuiMakeProp(u"Font", kXuiValueString, offsetof(Text, fontName), none, 0, XuiText_SetFont),
        XuiMakeProp(u"TextStyle", kXuiValueUnsigned, offsetof(Text, textStyle), XuiDefault_Unsigned(16), 8,
                    XuiText_SetTextStyle),
        XuiMakeProp(u"LineSpacingAdjust", kXuiValueInteger, offsetof(Text, lineSpacing), XuiDefault_Integer(0)),
        XuiMakeProp(u"DataAssociation", kXuiValueUnsigned, offsetof(Text, association), zero),
    };
    static const XuiPropDef kPresenter[] = {
        XuiMakeProp(u"SizeMode", kXuiValueUnsigned, offsetof(Image, sizeMode), zero, 0, XuiImage_SetSizeMode),
        XuiMakeProp(u"DataAssociation", kXuiValueUnsigned, offsetof(Image, association), zero),
        XuiMakeProp(u"BrushFlags", kXuiValueUnsigned, offsetof(Image, brushFlags), zero, 0, XuiImage_SetBrushFlags),
    };
    static const XuiPropDef kImage[] = {
        XuiMakeProp(u"SizeMode", kXuiValueUnsigned, offsetof(Image, sizeMode), zero, 0, XuiImage_SetSizeMode),
        XuiMakeProp(u"ImagePath", kXuiValueString, offsetof(Image, imagePath), none, 0x10, XuiImage_SetImagePath),
        XuiMakeProp(u"BrushFlags", kXuiValueUnsigned, offsetof(Image, brushFlags), zero, 0, XuiImage_SetBrushFlags),
    };
    static const XuiPropDef kGrid[] = {
        XuiMakeProp(u"TextureFileName", kXuiValueString, offsetof(Grid, textureFileName), none, 8,
                    XuiNineGrid_SetTextureFileName),
        XuiMakeProp(u"LeftOffset", kXuiValueUnsigned, offsetof(Grid, leftOffset), zero, 8,
                    XuiNineGrid_SetOffset<&Grid::leftOffset, kXuiValueUnsigned>),
        XuiMakeProp(u"TopOffset", kXuiValueUnsigned, offsetof(Grid, topOffset), zero, 8,
                    XuiNineGrid_SetOffset<&Grid::topOffset, kXuiValueUnsigned>),
        XuiMakeProp(u"RightOffset", kXuiValueUnsigned, offsetof(Grid, rightOffset), zero, 8,
                    XuiNineGrid_SetOffset<&Grid::rightOffset, kXuiValueUnsigned>),
        XuiMakeProp(u"BottomOffset", kXuiValueUnsigned, offsetof(Grid, bottomOffset), zero, 8,
                    XuiNineGrid_SetOffset<&Grid::bottomOffset, kXuiValueUnsigned>),
        XuiMakeProp(u"NoCenter", kXuiValueBool, offsetof(Grid, hidesCenter), XuiDefault_False(), 8,
                    XuiNineGrid_SetOffset<&Grid::hidesCenter, kXuiValueBool>),
    };

    int32_t result = XuiClass_Register(u"XuiTextPresenter", u"XuiElement", XuiTextPresenter_ProcessMessage,
                                       XuiInstance_Create<Text>, XuiTextPresenter_DestroyInstance, kText,
                                       static_cast<uint32_t>(std::size(kText)), &g_xuiTextPresenterClass);
    if (result >= 0)
        result = XuiClass_Register(u"XuiImagePresenter", u"XuiElement", XuiImagePresenter_ObjectProc,
                                   XuiImage_CreateInstance, XuiImagePresenter_DestroyInstance, kPresenter,
                                   static_cast<uint32_t>(std::size(kPresenter)), &g_xuiImagePresenterClass);
    if (result >= 0)
        result = XuiClass_Register(u"XuiImage", u"XuiElement", XuiImage_ObjectProc, XuiImage_CreateInstance,
                                   XuiImagePresenter_DestroyInstance, kImage,
                                   static_cast<uint32_t>(std::size(kImage)), &g_xuiImageClass);
    if (result >= 0)
        result = XuiClass_Register(u"XuiNineGrid", u"XuiElement", XuiNineGrid_ProcessMessage,
                                   XuiInstance_Create<Grid>, XuiNineGrid_DestroyInstance, kGrid,
                                   static_cast<uint32_t>(std::size(kGrid)), &g_xuiNineGridClass);
    return result;
}
