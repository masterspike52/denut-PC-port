#pragma once

#include <cstdint>

// XtlFontCache (FontCache.cpp), the XDK's glyph cache: what the game calls of it, not decompiled code.

struct D3DDevice;
struct D3DRect;
struct GameFontChar;
struct Matrix44;

struct FontCacheFont // a font of the metafont file
{
    uint8_t unk00;
    uint8_t file;            // 0x01, the file of the characters below 0x3000
    uint8_t eastAsianFile;   // 0x02, the file of the others
    uint8_t eastAsianOffset; // 0x03
    float scale;             // 0x04
    float eastAsianScale;    // 0x08
};
struct FontCacheFile // a font file, 0x82BEB3C0's record
{
    void* glyphTable; // 0x00
    uint32_t unk04;
    const char* path; // 0x08
    uint8_t height;   // 0x0C
};
struct FontCacheKey
{
    char16_t character;
    uint8_t file; // 0x02, from FontCache_FileOfCharacter
};
struct FontCacheGlyph
{
    uint8_t state; // 0x00, 0 once it's in the texture and 255 when still to be read
    int8_t a;      // 0x0A, the ABC widths
    int8_t b;      // 0x0B
    int8_t c;      // 0x0C
};
struct FontCacheWidths
{
    int8_t a;
    int8_t b;
    int8_t c;
};

extern int32_t g_fontReadsInFlight; // reads in flight
int32_t FontCache_Startup(const char* metafontPath);                                     // 0x82BECB58
void* FontCache_CreateGlyphCache(uint32_t width, uint32_t height, D3DDevice* device, uint32_t cellWidth,
                                 uint32_t cellHeight);                                   // 0x82BEC258
void FontCache_SetGlyphCache(D3DDevice* device, void* cache);                            // 0x82BED010
void FontCache_Update(void* cache);                                                      // 0x82BEBF40
const FontCacheFont* FontCache_GetFont(uint32_t index);                                  // 0x82BEB470, null past the last
const FontCacheFile* FontCache_util_82BEB3C0(uint32_t index);                            // 0x82BEB3C0, null past the last
uint8_t GameFontRenderer_util_82BEB100(const FontCacheFont* font, char16_t character);   // 0x82BEB100, a key's file
uint8_t GameFontRenderer_shared(const FontCacheKey* key);                                // 0x82BEB6C0, the file's size
float GameFontRenderer_util_82BEB618(const FontCacheFont* font);                         // 0x82BEB618, the line height
const FontCacheGlyph* GameFontRenderer_util_82BEB1B0(void* cache, const FontCacheKey* key); // 0x82BEB1B0, or null
FontCacheWidths GameFontRenderer_util_82BEB518(const FontCacheKey* key);                 // 0x82BEB518
void GameFontRenderer_util_82BEC7B8(void* cache, FontCacheKey key);                      // 0x82BEC7B8, asks for a glyph
int32_t GameFontRenderer_Precache_helper(void* cache, const char16_t* text,
                                         const FontCacheFont* font);                     // 0x82BECA88
void GameFontRenderer_Term_helper_82BED0A0();                                            // 0x82BED0A0
void GameFontRenderer_Term_helper(void* cache);                                          // 0x82BEC770
void GameFontRenderer_Term_helper_82BECF58();                                            // 0x82BECF58
// Draws the characters: 1 when a glyph isn't ready. A character's shadow colour is its colour's entry in
// shadowColours, or the first when colours lacks it; scales are for the two files, x then y.
int32_t GameFontRenderer_util_82BF2EA8(D3DDevice* device, void* cache, const FontCacheFont* font, float darkening,
                                       const float* filterWeights, float scaleX, float scaleY, float scaleX2, float scaleY2,
                                       const GameFontChar* characters, uint32_t count, const Matrix44* matrix,
                                       const D3DRect* rect, const uint32_t* colours, const uint32_t* shadowColours,
                                       uint32_t colourCount); // 0x82BF2EA8
