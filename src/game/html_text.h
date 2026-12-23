#pragma once

#include <cstdint>

#include "core/asset_id.h"
#include "core/inline_array.h"

constexpr int kHtmlTextLength = 2048;
constexpr int kHtmlStyleCount = 4;
constexpr int kHtmlButtonCount = 12;
constexpr char16_t kHtmlFirstButtonGlyph = 0xE000; // the private-use characters the button textures draw

// The text HtmlText_Build makes for an HTML control, with what it holds on to; 0x1030 bytes on the Xbox.
struct HtmlTextBuffer
{
    char16_t text[kHtmlTextLength]; // 0x0000
    InlineArray glyphs;   // 0x1000, the button glyphs it uses, as char16_t
    InlineArray openTags; // 0x1014, the tags still open, as Mem_Alloc'd char16_t*, the innermost first
    int32_t unk1028; // 0x1028, 38 for a speech bubble
    void* resources; // 0x102C, XUI resources HtmlTextBuffer_Release frees
};

// One button glyph in use, with the texture XUI draws it from; 12 bytes on the Xbox.
struct HtmlGlyphUse
{
    char16_t glyph;   // 0x00, the glyph
    void* texture;    // 0x04, its texture asset
    int32_t useCount; // 0x08, the buffers using it
};

extern int32_t g_htmlText;                             // 0x82E1A0C0, set by HtmlText_Init
extern InlineArray g_htmlGlyphUses;                    // HtmlGlyphUse elements
extern char16_t g_htmlPrefixes[kHtmlStyleCount][128];  // the prefixes: speechbig, speech, infobig, infosmall
extern char16_t g_htmlPostfixes[kHtmlStyleCount][32];  // the postfixes: speech, speech, info, info
extern char16_t g_htmlNewlines[2][32];                 // "newline", "doublenewline"
extern char16_t g_htmlColours[18][12];                 // the colours: white, black, red, blue, green, ...
extern AssetId g_htmlButtonTextures[kHtmlButtonCount]; // buttontex_a to buttontex_rstick

void HtmlText_Init();     // 0x8255CDA0
void HtmlText_Shutdown(); // 0x8255BFB8
bool HtmlText_ReadStyle(void* sheet, const char* name, char16_t* out, int32_t capacity); // 0x823630F0
bool HtmlText_AppendNamedMarkup(const char16_t* name, char16_t* text); // 0x8255C6E0
char16_t HtmlText_ButtonGlyph(const char16_t* name);                   // 0x8255CA40, '!' for none
void HtmlTextBuffer_UseGlyph(HtmlTextBuffer* buffer, char16_t glyph); // 0x8255CBC8
void HtmlTextBuffer_Release(HtmlTextBuffer* buffer);                  // 0x8255CCA8
int32_t HtmlText_ButtonGlyphCallback(void* unk, char16_t glyph, int32_t unk2, uint16_t* width, uint16_t* height,
                                     uint16_t* valign, void** texture, float* uv); // 0x8255D188
void HtmlText_Build(HtmlTextBuffer* buffer, const char16_t* text, uint32_t maxLength, int32_t styled,
                    int32_t style); // 0x8255C0F8
