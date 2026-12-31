#include <cstddef>
#include <iterator>

#include "xui/controls.h"
#include "xui/core.h"
#include "xui/object.h"
#include "xui/render.h"

void* g_xuiTextClass = nullptr;

namespace
{
struct TextData // 36 bytes on the Xbox
{
    void* object = nullptr;             // 0x00, its handle
    uint32_t colour = 0xFF000000;       // 0x04
    uint32_t shadowColour = 0x80000000; // 0x08
    float pointSize = 14.0f;            // 0x0C
    char16_t* fontName = nullptr;       // 0x10
    void* font = nullptr;               // 0x14, made when it's first needed
    uint32_t style = 0x10;              // 0x18
    int32_t lineSpacing = 0;            // 0x1C
    char16_t* text = nullptr;           // 0x20

    TextData() = default;
    TextData(const TextData&) = delete;
    TextData& operator=(const TextData&) = delete;
    ~TextData()
    {
        if (font)
            XuiReleaseFont(font);
        XuiFree(fontName);
        XuiFree(text);
    }
};
constexpr uint32_t kFontStyles = 0xE; // the text style's bits a font is made with

TextData* TextOf(void* object)
{
    void* const text = XuiGetClassObject(object, g_xuiTextClass);
    void* instance = nullptr;
    if (text)
        XuiCpp_InstanceFromHandle(text, &instance);
    return static_cast<TextData*>(instance);
}

// Once there's a font its replacement has to work before anything changes.
int32_t ReplaceFont(TextData* text, const char16_t* name, float pointSize, uint32_t style)
{
    void* font = nullptr;
    const int32_t result = XuiCreateFont(name, pointSize, style, 0, &font);
    if (result < 0)
        return result;
    if (text->font)
        XuiReleaseFont(text->font);
    text->font = font;
    return kXuiOk;
}

int32_t MakeFont(TextData* text)
{
    return text->font ? kXuiOk : ReplaceFont(text, text->fontName, text->pointSize, text->style);
}

// 0x82A15CF0 with 0x82A145B8
int32_t XuiText_SetPointSize(uint32_t, void* object, const XUIElementPropVal* value)
{
    TextData* const text = TextOf(object);
    if (!text)
        return kXuiErrorNoElement;
    if (value->type != kXuiValueFloat)
        return kXuiErrorArgument;
    const float pointSize = XuiValue_Float(value);
    const int32_t result = text->font ? ReplaceFont(text, text->fontName, pointSize, text->style) : kXuiOk;
    if (result >= 0)
        text->pointSize = pointSize;
    return result;
}

// 0x82A15C90 with 0x82A15C00
int32_t XuiText_SetFont(uint32_t, void* object, const XUIElementPropVal* value)
{
    TextData* const text = TextOf(object);
    if (!text)
        return kXuiErrorNoElement;
    if (value->type != kXuiValueString)
        return kXuiErrorArgument;
    const int32_t result =
        text->font ? ReplaceFont(text, XuiValue_String(value), text->pointSize, text->style) : kXuiOk;
    return result < 0 ? result : XuiClass_XuiCopyString(&text->fontName, XuiValue_String(value));
}

// 0x82A15D50 with 0x82A14640
int32_t XuiText_SetTextStyle(uint32_t, void* object, const XUIElementPropVal* value)
{
    TextData* const text = TextOf(object);
    if (!text)
        return kXuiErrorNoElement;
    if (value->type != kXuiValueUnsigned)
        return kXuiErrorArgument;
    const uint32_t style = XuiValue_Number(value);
    int32_t result = kXuiOk;
    if (text->font && ((text->style ^ style) & kFontStyles) != 0)
        result = ReplaceFont(text, text->fontName, text->pointSize, style);
    if (result >= 0)
        text->style = style;
    return result;
}

// 0x82A146E0
int32_t XuiText_ProcessMessage(void*, XuiMessage* message, void* instance)
{
    auto* const text = static_cast<TextData*>(instance);
    switch (message->id)
    {
    case kXmRender:
    {
        message->isHandled = 1;
        if (!text->text)
            return kXuiOk;
        const int32_t result = MakeFont(text);
        if (result < 0)
            return result;
        const XuiTextStyle style{text->colour, text->shadowColour, text->font, text->lineSpacing};
        return XuiText_DrawInElement(&style, text->object, text->text, text->style, 0.0f, 0, nullptr,
                                     static_cast<XuiRenderData*>(message->payload));
    }
    case kXmDiscardResources:
        if ((*static_cast<const uint32_t*>(message->payload) & 4) != 0 && text->font)
        {
            XuiReleaseFont(text->font);
            text->font = nullptr;
        }
        return kXuiOk;
    case kXmInitResources:
        return text->text ? MakeFont(text) : kXuiOk;
    default:
        return kXuiOk;
    }
}
} // namespace

int32_t XuiText_Register()
{
    static const XuiPropDef properties[] = {
        XuiMakeProp(u"Text", kXuiValueString, offsetof(TextData, text), XuiDefault_EmptyString(), 4),
        XuiMakeProp(u"TextColor", kXuiValueColor, offsetof(TextData, colour), XuiDefault_Color(0xFF000000)),
        XuiMakeProp(u"DropShadowColor", kXuiValueColor, offsetof(TextData, shadowColour),
                    XuiDefault_Color(0x80000000)),
        XuiMakeProp(u"PointSize", kXuiValueFloat, offsetof(TextData, pointSize), XuiDefault_Float(14.0f), 0xC,
                    XuiText_SetPointSize),
        XuiMakeProp(u"Font", kXuiValueString, offsetof(TextData, fontName), XuiDefault_EmptyString(), 0,
                    XuiText_SetFont),
        XuiMakeProp(u"TextStyle", kXuiValueUnsigned, offsetof(TextData, style), XuiDefault_Unsigned(0x10), 8,
                    XuiText_SetTextStyle),
        XuiMakeProp(u"LineSpacingAdjust", kXuiValueInteger, offsetof(TextData, lineSpacing), XuiDefault_Integer(0)),
    };
    return XuiClass_Register(u"XuiText", u"XuiElement", XuiText_ProcessMessage, XuiInstance_Create<TextData>,
                             XuiInstance_Delete<TextData>, properties, static_cast<uint32_t>(std::size(properties)),
                             &g_xuiTextClass);
}

// 0x82A25780
void XuiTextElement_SetText(void* element, const char16_t* text)
{
    if (TextData* const data = TextOf(element))
        XuiClass_XuiCopyString(&data->text, text);
}

// 0x82A257D0
const char16_t* XuiTextElement_GetText(void* element)
{
    const TextData* const data = TextOf(element);
    return data ? data->text : nullptr;
}

// 0x82A27378 with 0x82A26098
void XuiTextElement_MeasureText(void* element, const char16_t* text, float* rect)
{
    if (!rect)
        return;
    TextData* const data = TextOf(element);
    if (!data)
        return;
    rect[0] = 0.0f;
    rect[1] = 0.0f;
    XuiElementGetBounds(element, &rect[2], &rect[3]);
    if (!text || MakeFont(data) >= 0)
        XuiFont_MeasureText(data->font, text, -1, data->style, data->lineSpacing, rect);
}
