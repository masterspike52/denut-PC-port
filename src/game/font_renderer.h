#pragma once

#include <cstddef>
#include <cstdint>
#include <map>

struct D3DRect;
struct Matrix44;

struct XuiTypeface // XUI's TypefaceDescriptor
{
    const char16_t* name;
    const char16_t* locator;
    const char16_t* fallback; // 0x08
    float baselineAdjust;     // 0x0C
    const char16_t* reserved; // 0x10
};
struct XuiFontMetrics // XUIFontMetrics
{
    float lineHeight; // 0x00, the line height and a tenth
    float ascent;     // 0x04, the line height
    float descent;    // 0x08, 0
    float maxWidth;      // the line height
    float maxHeight;      // the line height
    float maxAdvance;      // the line height
};
struct XuiCharMetrics // XUICharMetrics
{
    float minX;
    float minY;
    float maxX;
    float maxY;
    float advance;
};
struct GameFontChar // a character to draw, 20 bytes
{
    char16_t character;
    uint32_t shadowFlags; // 0x04, bit 0 and bit 15 pick the kinds of shadow
    uint32_t colour;
    float x;
    float y;
};

struct GameFont // 8 bytes, from FontCache_Alloc
{
    uint8_t index; // the FontCache font
    float size;    // in pixels
};

// The font renderer the game gives XUI (vtable 0x82112D1C). Results are HRESULTs, and a font is a key of fonts.
class GameFontRenderer
{
public:
    GameFontRenderer();          // 0x822F3DD8, as the static's construction
    virtual ~GameFontRenderer(); // 0x822F3F08

    float dotsPerInch = 96.0f;           // 0x04, the dots per inch
    int32_t capsMode = 1;                // 0x08
    std::map<uint32_t, GameFont*> fonts; // 0x0C
    uint32_t shadowMode = 0;   // 0x2C, 2 turns the first kind of shadow into the second
    void* fontCache = nullptr; // 0x30, ticked by the loading screen
};

GameFontRenderer* UISystem_Get(); // 0x821BD0D8

int32_t GameFontRenderer_Init(GameFontRenderer* renderer, float dotsPerInch);  // 0x822F3FA0
void GameFontRenderer_Term(GameFontRenderer* renderer);                        // 0x822F40A8
int32_t GameFontRenderer_GetCaps(GameFontRenderer* renderer, uint32_t* caps);  // 0x822F4198
int32_t GameFontRenderer_CreateFont(GameFontRenderer* renderer, const XuiTypeface* typeface, float size,
                                    uint32_t style, int32_t unk, void** font); // 0x822F41C8
void GameFontRenderer_ReleaseFont(GameFontRenderer* renderer, void* font);     // 0x822F42D8
int32_t GameFontRenderer_GetFontMetrics(GameFontRenderer* renderer, void* font, XuiFontMetrics* metrics); // 0x822F4380
int32_t GameFontRenderer_GetCharMetrics(GameFontRenderer* renderer, void* font, char16_t character,
                                        XuiCharMetrics* metrics); // 0x822F44C0
// Draws the characters within the rect through the matrix: 1 when a glyph isn't ready yet. Moves the
// characters by their glyphs' left edges and turns the button ones into spaces.
int32_t GameFontRenderer_DrawCharacters(GameFontRenderer* renderer, void* font, GameFontChar* characters, uint32_t count,
                                  const D3DRect* rect, void* dc, const Matrix44* matrix); // 0x822F47E8

constexpr size_t kFontCachePathLength = 261;
void GameFont_GetCachePaths(int32_t language, char* metafontPath, char* precachePath);  // 0x822F4EE8
int32_t GameFontRenderer_Precache(GameFontRenderer* renderer, const char* path);        // 0x822F51F8

// Draws a textured quad with a vertex colour of 0xRRGGBBAA; a null matrix is the display in pixels.
void GameFontRenderer_DrawButtonQuad(const Matrix44* matrix, const float* min, const float* max, const float* uvMax,
                                      const float* uvMin, uint32_t colour, float offset, float aspect); // 0x822E0B88
void GameFontRenderer_DrawTexturedQuad(const Matrix44* matrix, const float* min, const float* max,
                                               const float* uvMax, const float* uvMin, uint32_t colour, float offset,
                                               float aspect); // 0x822E94D8
Matrix44* Matrix44_OrthographicOffCentre(Matrix44* out, float top, float bottom, float left, float right,
                                                    float nearZ, float farZ); // 0x829FB670
