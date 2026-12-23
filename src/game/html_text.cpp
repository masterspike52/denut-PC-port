#include "game/html_text.h"

#include <cstring>

#include "assets/d3d_texture.h"
#include "core/io/file_requests.h"
#include "core/io/file_streamer.h"
#include "core/memory.h"
#include "core/string_util.h"
#include "game/app.h"
#include "game/asset_handlers.h"
#include "game/loading_screen.h"
#include "game/localization.h"
#include "game/named_assets.h"
#include "libraries/xui.h"

int32_t g_htmlText;
InlineArray g_htmlGlyphUses;                    // 0x82E1A0C8
char16_t g_htmlPrefixes[kHtmlStyleCount][128];  // 0x82E1A0E0
char16_t g_htmlPostfixes[kHtmlStyleCount][32];  // 0x82E1A4E0
char16_t g_htmlNewlines[2][32];                 // 0x82E1A5E0
char16_t g_htmlColours[18][12];                 // 0x82E1A660
AssetId g_htmlButtonTextures[kHtmlButtonCount]; // 0x82E1A810

namespace
{
// Indexes into g_htmlColours.
enum HtmlColour
{
    Colour_White,
    Colour_Black,
    Colour_Red,
    Colour_Blue,
    Colour_Green,
    Colour_Yellow,
    Colour_Brown,
    Colour_Pink,
    Colour_Grey,
    Colour_YellowyBrown,
    Colour_MpBlue,
    Colour_MpBrown,
    Colour_MpPink,
    Colour_MpBlack,
    Colour_MpSilver,
    Colour_MpGreenLime,
    Colour_MpYellow,
    Colour_MpRed,
};

struct StyleRead
{
    const char* name;
    char16_t* out;
    int32_t capacity;
};

// HtmlText_Init's reads, in its order.
const StyleRead kStyleReads[] = {
    {"speechbig_prefix", g_htmlPrefixes[0], 128},
    {"speech_prefix", g_htmlPrefixes[1], 128},
    {"speech_postfix", g_htmlPostfixes[0], 32},
    {"speech_postfix", g_htmlPostfixes[1], 32},
    {"infobig_prefix", g_htmlPrefixes[2], 128},
    {"info_postfix", g_htmlPostfixes[2], 32},
    {"infosmall_prefix", g_htmlPrefixes[3], 128},
    {"info_postfix", g_htmlPostfixes[3], 32},
    {"newline", g_htmlNewlines[0], 32},
    {"doublenewline", g_htmlNewlines[1], 32},
    {"white", g_htmlColours[Colour_White], 12},
    {"black", g_htmlColours[Colour_Black], 12},
    {"red", g_htmlColours[Colour_Red], 12},
    {"green", g_htmlColours[Colour_Green], 12},
    {"blue", g_htmlColours[Colour_Blue], 12},
    {"yellow", g_htmlColours[Colour_Yellow], 12},
    {"brown", g_htmlColours[Colour_Brown], 12},
    {"pink", g_htmlColours[Colour_Pink], 12},
    {"grey", g_htmlColours[Colour_Grey], 12},
    {"yellowybrown", g_htmlColours[Colour_YellowyBrown], 12},
    {"mpblue", g_htmlColours[Colour_MpBlue], 12},
    {"mpbrown", g_htmlColours[Colour_MpBrown], 12},
    {"mppink", g_htmlColours[Colour_MpPink], 12},
    {"mpblack", g_htmlColours[Colour_MpBlack], 12},
    {"mpsilver", g_htmlColours[Colour_MpSilver], 12},
    {"mpgreenlime", g_htmlColours[Colour_MpGreenLime], 12},
    {"mpyellow", g_htmlColours[Colour_MpYellow], 12},
    {"mpred", g_htmlColours[Colour_MpRed], 12},
};

const char* const kButtonTextures[kHtmlButtonCount] = {
    "buttontex_a",  "buttontex_b",  "buttontex_x",    "buttontex_y",    "buttontex_ls",     "buttontex_rs",
    "buttontex_lt", "buttontex_rt", "buttontex_back", "buttontex_dpad", "buttontex_lstick", "buttontex_rstick",
};

struct NamedMarkup
{
    const char16_t* name;
    const char16_t* text;
};

// HtmlText_AppendNamedMarkup's names, in the order it compares them.
const NamedMarkup kNamedMarkup[] = {
    {u"NL", g_htmlNewlines[0]},
    {u"DNL", g_htmlNewlines[1]},
    {u"RED", g_htmlColours[Colour_Red]},
    {u"WHITE", g_htmlColours[Colour_White]},
    {u"BLACK", g_htmlColours[Colour_Black]},
    {u"GREEN", g_htmlColours[Colour_Green]},
    {u"BLUE", g_htmlColours[Colour_Blue]},
    {u"YELLOW", g_htmlColours[Colour_Yellow]},
    {u"BROWN", g_htmlColours[Colour_Brown]},
    {u"PINK", g_htmlColours[Colour_Pink]},
    {u"GREY", g_htmlColours[Colour_Grey]},
    {u"YELLOWY_BROWN", g_htmlColours[Colour_YellowyBrown]},
    {u"MPBLUE", g_htmlColours[Colour_MpBlue]},
    {u"MPBROWN", g_htmlColours[Colour_MpBrown]},
    {u"MPPINK", g_htmlColours[Colour_MpPink]},
    {u"MPBLACK", g_htmlColours[Colour_MpBlack]},
    {u"MPSILVER", g_htmlColours[Colour_MpSilver]},
    {u"MPGREENLIME", g_htmlColours[Colour_MpGreenLime]},
    {u"MPYELLOW", g_htmlColours[Colour_MpYellow]},
    {u"MPRED", g_htmlColours[Colour_MpRed]},
};

// HtmlText_ButtonGlyph's names for the glyphs after 'A''s.
const char16_t* const kButtonNames[kHtmlButtonCount - 1] = {
    u"B", u"X", u"Y", u"LS", u"RS", u"LT", u"RT", u"BACK", u"DPAD", u"LSTICK", u"RSTICK",
};

constexpr int32_t kGlyphSize = 38;
constexpr uint32_t kReleaseResources = 5;

HtmlGlyphUse* GlyphUses()
{
    return reinterpret_cast<HtmlGlyphUse*>(g_htmlGlyphUses.data);
}

int32_t GlyphUseCount()
{
    return static_cast<int32_t>((g_htmlGlyphUses.end - g_htmlGlyphUses.data) / sizeof(HtmlGlyphUse));
}

// Copies a tag's name up to a space or '>'. The Xbox doesn't stop at the text's end; the port does.
void ReadTagName(const char16_t* tag, char16_t* name)
{
    int32_t length = 0;
    while (length < kHtmlTextLength && tag[length] && tag[length] != u' ' && tag[length] != u'>')
    {
        name[length] = tag[length];
        ++length;
    }
    name[length] = u'\0';
}

// Puts a copy of the name in front of the open tags.
void PushTag(HtmlTextBuffer* buffer, const char16_t* name)
{
    InlineArray& tags = buffer->openTags;
    const uint16_t count = tags.count;
    auto* slot = static_cast<char16_t**>(InlineArray_Push(&tags));
    if (count)
    {
        slot = reinterpret_cast<char16_t**>(tags.data);
        std::memmove(tags.data + tags.elementSize, tags.data,
                     static_cast<size_t>(tags.end - tags.elementSize - tags.data));
    }
    const size_t length = WString_Length(name);
    *slot = static_cast<char16_t*>(Mem_Alloc(static_cast<uint32_t>((length + 1) * sizeof(char16_t))));
    WString_CopyS(*slot, length + 1, name);
}

// Drops the innermost open tag when it has the name. The Xbox reads the first slot even with none open.
void PopTag(HtmlTextBuffer* buffer, const char16_t* name)
{
    InlineArray& tags = buffer->openTags;
    if (tags.end == tags.data)
        return;
    auto** top = reinterpret_cast<char16_t**>(tags.data);
    if (WString_Compare(*top, name) != 0)
        return;
    if (*top)
        Mem_Free(*top);
    InlineArray_Remove(&tags, top);
}

void TrackTag(HtmlTextBuffer* buffer, const char16_t* tag, char16_t* name)
{
    if (*tag == u'/')
    {
        ReadTagName(tag + 1, name);
        PopTag(buffer, name);
    }
    else
    {
        ReadTagName(tag, name);
        PushTag(buffer, name);
    }
}
} // namespace

// 0x823630F0. A style missing from the sheet reads as "Unknown tag".
bool HtmlText_ReadStyle(void* sheet, const char* name, char16_t* out, int32_t capacity)
{
    if (LocText_LookUpPrefixed(sheet, "html", name, out, capacity, 1))
        return true;
    WString_Printf(out, static_cast<size_t>(capacity), u"Unknown tag");
    return true;
}

// 0x8255CDA0. Reads the styles from "htmlstylesheet" and finds the button textures.
void HtmlText_Init()
{
    AssetId id;
    NamedAssets_Find("htmlstylesheet", &id);
    void* sheet = Asset_Get(&id, 0);
    for (const StyleRead& read : kStyleReads)
        HtmlText_ReadStyle(sheet, read.name, read.out, read.capacity);
    Asset_Release(sheet);

    for (int i = 0; i < kHtmlButtonCount; ++i)
        NamedAssets_Find(kButtonTextures[i], &g_htmlButtonTextures[i]);
    InlineArray_Init(&g_htmlGlyphUses, sizeof(HtmlGlyphUse), 4, 0);
    g_htmlText = 1;
}

// 0x8255BFB8
void HtmlText_Shutdown()
{
    InlineArray_Free(&g_htmlGlyphUses);
    g_htmlText = 0;
}

// 0x8255C6E0. Appends the markup a name like "RED" or "NL" stands for.
bool HtmlText_AppendNamedMarkup(const char16_t* name, char16_t* text)
{
    for (const NamedMarkup& markup : kNamedMarkup)
    {
        if (WString_Compare(name, markup.name) == 0)
        {
            WString_AppendS(text, kHtmlTextLength, markup.text);
            return true;
        }
    }
    return false;
}

// 0x8255CA40
char16_t HtmlText_ButtonGlyph(const char16_t* name)
{
    for (int i = 0; i < kHtmlButtonCount - 1; ++i)
    {
        if (WString_Compare(name, kButtonNames[i]) == 0)
            return static_cast<char16_t>(kHtmlFirstButtonGlyph + 1 + i);
    }
    return u'!';
}

// 0x8255CBC8. A button glyph's first user loads its texture and has XUI draw it through the callback.
void HtmlTextBuffer_UseGlyph(HtmlTextBuffer* buffer, char16_t glyph)
{
    bool found = false;
    HtmlGlyphUse* uses = GlyphUses();
    for (int32_t i = 0; i < GlyphUseCount(); ++i)
    {
        if (uses[i].glyph == glyph)
        {
            ++uses[i].useCount;
            found = true;
            break;
        }
    }
    if (!found && glyph >= kHtmlFirstButtonGlyph && glyph < kHtmlFirstButtonGlyph + kHtmlButtonCount)
    {
        AssetId id = g_htmlButtonTextures[glyph - kHtmlFirstButtonGlyph];
        auto* use = static_cast<HtmlGlyphUse*>(InlineArray_Push(&g_htmlGlyphUses));
        use->glyph = glyph;
        use->useCount = 1;
        use->texture = Asset_Get(&id, 0);
        XuiFontSetCustomGlyph(glyph, HtmlText_ButtonGlyphCallback, g_app->deviceContext);
    }
    *static_cast<char16_t*>(InlineArray_Push(&buffer->glyphs)) = glyph;
}

// 0x8255CCA8. Frees the XUI resources, but leaves resources set, and drops the buffer's glyphs.
void HtmlTextBuffer_Release(HtmlTextBuffer* buffer)
{
    if (buffer->resources)
        XuiFreeResources(buffer->resources, kReleaseResources);

    InlineArray& used = buffer->glyphs;
    if (used.end == used.data)
        return;
    auto* glyph = reinterpret_cast<char16_t*>(used.data);
    auto* const last = reinterpret_cast<char16_t*>(used.end);
    for (; glyph < last; ++glyph)
    {
        int32_t count = GlyphUseCount();
        for (int32_t i = 0; i < count; ++i)
        {
            HtmlGlyphUse& use = GlyphUses()[i];
            if (use.glyph != *glyph)
                continue;
            if (--use.useCount == 0)
            {
                XuiFontSetCustomGlyph(use.glyph, nullptr, nullptr);
                use.glyph = u'\0';
                Asset_Release(use.texture);
                use.texture = nullptr;
                InlineArray_Remove(&g_htmlGlyphUses, &use);
                --i;
                --count;
            }
            *glyph = u'\0';
        }
    }
    used.count = 0;
    used.end = used.data;
}

// 0x8255D188. Gives XUI a button glyph's texture, the whole of it in a 38 by 38 cell.
int32_t HtmlText_ButtonGlyphCallback(void*, char16_t glyph, int32_t, uint16_t* width, uint16_t* height,
                                     uint16_t* valign, void** texture, float* uv)
{
    void* device = g_app->deviceContext;
    *width = kGlyphSize;
    *height = kGlyphSize;
    *valign = 1;
    uv[0] = 0.0f;
    uv[1] = 0.0f;
    uv[2] = 1.0f;
    uv[3] = 1.0f;

    // The Xbox passes an unset texture for a kind 6 asset; the port passes null.
    D3DTexture* d3dTexture = nullptr;
    const HtmlGlyphUse* uses = GlyphUses();
    for (int32_t i = 0; i < GlyphUseCount(); ++i)
    {
        if (uses[i].glyph == glyph)
        {
            TextureResource_D3DTexture(static_cast<const TextureAsset*>(uses[i].texture), &d3dTexture);
            break;
        }
    }
    return XuiD3DTexture_Create(device, d3dTexture, texture);
}

// 0x8255C0F8. Styled text gets the style's prefix and postfix and keeps its <tags>, which unstyled text loses.
// Both turn [NAME]s into markup, close the tags left open and cut the text after maxLength with "...".
void HtmlText_Build(HtmlTextBuffer* buffer, const char16_t* text, uint32_t maxLength, int32_t styled, int32_t style)
{
    char16_t* out = buffer->text;
    if (!text || !*text)
    {
        *out = u'\0';
        return;
    }

    const size_t length = WString_Length(text);
    auto* copy = static_cast<char16_t*>(Mem_Alloc(static_cast<uint32_t>((length + 1) * sizeof(char16_t))));
    WString_CopyS(copy, length + 1, text);
    if (styled)
        WString_CopyS(out, kHtmlTextLength, g_htmlPrefixes[style]);
    else
        *out = u'\0';

    char16_t name[kHtmlTextLength + 1];
    char16_t* pending = copy; // the text not yet appended
    char16_t* c = copy;
    do
    {
        const char16_t ch = *c;
        const bool cut = styled ? ch == u'[' : (ch == u'[' || ch == u'<');
        if (cut)
        {
            if (ch == u'<')
            {
                // The Xbox doesn't check for the closing '>'.
                char16_t* close = WString_FindChar(c, u'>');
                *c = u'\0';
                TrackTag(buffer, c + 1, name);
                *close = u'\0';
                c = close + 1;
                WString_AppendS(out, kHtmlTextLength, pending);
            }
            else
            {
                char16_t* close = WString_FindChar(c, u']');
                *c = u'\0';
                const char16_t* markup = c + 1;
                *close = u'\0';
                c = close + 1;
                WString_AppendS(out, kHtmlTextLength, pending);
                if (!HtmlText_AppendNamedMarkup(markup, out))
                {
                    const char16_t glyph =
                        WString_Compare(markup, u"A") == 0 ? kHtmlFirstButtonGlyph : HtmlText_ButtonGlyph(markup);
                    const char16_t glyphText[2] = {glyph, u'\0'};
                    if (glyph != u'!')
                    {
                        HtmlTextBuffer_UseGlyph(buffer, glyph);
                        WString_AppendS(out, kHtmlTextLength, glyphText);
                    }
                }
            }
            pending = c;
            continue;
        }

        if (ch == u'<')
            TrackTag(buffer, c + 1, name);
        ++c;
        if (maxLength && maxLength < static_cast<uint32_t>(c - copy) && *c)
        {
            *c = u'\0';
            WString_AppendS(out, kHtmlTextLength, pending);
            WString_AppendS(out, kHtmlTextLength, u"...");
            pending = c;
        }
    } while (*c);

    if (*pending)
        WString_AppendS(out, kHtmlTextLength, pending);

    InlineArray& tags = buffer->openTags;
    while (tags.end != tags.data)
    {
        auto** top = reinterpret_cast<char16_t**>(tags.data);
        WString_AppendS(out, kHtmlTextLength, u"</");
        WString_AppendS(out, kHtmlTextLength, *top);
        WString_AppendS(out, kHtmlTextLength, u">");
        if (*top)
            Mem_Free(*top);
        InlineArray_Remove(&tags, top);
    }

    if (styled)
        WString_AppendS(out, kHtmlTextLength, g_htmlPostfixes[style]);
    Mem_Free(copy);
}
