#include "game/font_renderer.h"

#include <algorithm>
#include <bit>
#include <cmath>
#include <cstdlib>

#include "core/frame_timer.h"
#include "core/math.h"
#include "core/string_util.h"
#include "game/camera.h"
#include "game/display.h"
#include "game/font_cache_files.h"
#include "game/global_shaders.h"
#include "game/html_text.h"
#include "game/level_shapes.h"
#include "game/localization.h"
#include "libraries/d3d.h"
#include "libraries/font_cache.h"
#include "libraries/xui.h"
#include "platform/platform.h"

namespace
{
constexpr int32_t kFail = static_cast<int32_t>(0x80004005);       // E_FAIL
constexpr int32_t kInvalidArg = static_cast<int32_t>(0x80070057); // E_INVALIDARG
constexpr float kPi = 3.1415927f;
constexpr float kInchesPerPoint = 0.013888889f;
constexpr uint8_t kGlyphReady = 0;
constexpr uint8_t kGlyphMissing = 255;

// The private characters: the first twelve are the pad's buttons, which are textures of their own.
constexpr char16_t kFirstCustomGlyph = 0xE000;
constexpr char16_t kEndButtonGlyph = 0xE00C;
constexpr char16_t kEndCustomGlyph = 0xF8FF;

constexpr uint32_t kShadowFlag = 1;
constexpr uint32_t kSecondShadowFlag = 0x8000;
constexpr float kFontFilterWeights[10] = {0.0f, 0.0f, 0.0f, 0.0f, 0.1f, 0.0f, 0.0f, 0.0f, 0.0f, 0.01f}; // 0x821073E4
constexpr uint32_t unk_821073E0 = 0xFF000000;
constexpr uint32_t unk_821073DC = 0xFF0F0F0F;

uint32_t KeyOf(const void* font)
{
    return static_cast<uint32_t>(reinterpret_cast<uintptr_t>(font));
}

const GameFont* FindFont(const GameFontRenderer* renderer, const void* font)
{
    const auto found = renderer->fonts.find(KeyOf(font));
    return found != renderer->fonts.end() ? found->second : nullptr;
}

FontCacheKey MakeKey(const FontCacheFont* font, char16_t character)
{
    return FontCacheKey{character, GameFontRenderer_util_82BEB100(font, character)};
}

float ScaleOf(const GameFont* font, const FontCacheKey& key)
{
    return font->size / static_cast<float>(GameFontRenderer_shared(&key));
}

// Places the glyphs and grows the clip to hold them: false when one isn't in the cache's texture yet.
bool PlaceGlyphs(GameFontRenderer* renderer, const GameFont* font, const FontCacheFont* cacheFont,
                 GameFontChar* characters, uint32_t count, D3DRect* clip, bool* hasButtons)
{
    constexpr float kHighestTop = -7.0f;
    for (uint32_t i = 0; i < count; ++i)
    {
        GameFontChar& c = characters[i];
        if (c.character >= kFirstCustomGlyph && c.character < kEndCustomGlyph)
        {
            if (c.character < kEndButtonGlyph)
                *hasButtons = true;
            continue;
        }

        const FontCacheKey key = MakeKey(cacheFont, c.character);
        const FontCacheGlyph* const glyph = GameFontRenderer_util_82BEB1B0(renderer->fontCache, &key);
        if (!glyph || glyph->state != kGlyphReady)
            return false;
        const float scale = ScaleOf(font, key);
        c.x += std::floor(static_cast<float>(glyph->a) * scale);
        const float width = std::ceil(static_cast<float>(glyph->b) * scale);
        clip->x1 = std::min(clip->x1, static_cast<int32_t>(c.x));
        clip->x2 = std::max(clip->x2, static_cast<int32_t>(width + c.x));
        if (c.y < static_cast<float>(clip->y1))
            clip->y1 = static_cast<int32_t>(std::max(c.y, kHighestTop));
        if (c.shadowFlags == kShadowFlag && renderer->shadowMode == 2)
            c.shadowFlags = kSecondShadowFlag;
    }
    return true;
}

// Draws a button with a slow pulse, clipped to the rect.
void DrawButton(const GameFontChar& c, const D3DRect& clip, const Matrix44* matrix, float aspect)
{
    constexpr uint32_t kMaxSize = 50;
    uint16_t width;
    uint16_t height;
    uint16_t valign;
    void* object = nullptr;
    float uv[4];
    HtmlText_ButtonGlyphCallback(nullptr, c.character, 0, &width, &height, &valign, &object, uv);
    auto size = static_cast<uint16_t>(clip.y2 - clip.y1);
    if (size > kMaxSize)
        size = 35;
    auto* const texture = static_cast<XuiD3DTexture*>(object);
    if (!texture)
        return;

    if (D3DTexture* const base = texture->GetBaseTexture())
    {
        const float time = Time_SinceStartup();
        const float phase = time - static_cast<float>(std::llrint(time - 0.49999999));
        const float grow = Math_Sin_8221C130(phase * kPi) * -2.0f - 4.0f;
        const float extent = static_cast<float>(size);
        const float inverseAspect = 1.0f / aspect;
        const float min[2] = {c.x - grow, (c.y - grow) * inverseAspect};
        const float max[2] = {c.x + extent + grow, (c.y + extent - 1.0f + grow) * inverseAspect};
        const uint32_t colour = 0xFFFFFF00 | c.colour >> 24;
        D3DDevice_SetTexture(g_device, 0, base, 1ull << 31);

        // The matrix goes to pixels, and the clip rect is still in layout units.
        const float height = static_cast<float>(g_displaySettings.height);
        const float yOffset = -(inverseAspect * height - height) * 0.5f;
        const float pixels = Layout_PixelsPerUnit();
        const Vec4& translation = matrix->r[3];
        const D3DRect scissor{static_cast<int32_t>(static_cast<float>(clip.x1) * pixels + translation.x),
                              static_cast<int32_t>(static_cast<float>(clip.y1) * pixels + translation.y + yOffset),
                              static_cast<int32_t>(static_cast<float>(clip.x2) * pixels + translation.x),
                              static_cast<int32_t>(static_cast<float>(clip.y2) * pixels + translation.y + yOffset)};
        D3DDevice_SetScissorRect(g_device, &scissor);
        g_device->scissorTest = 1;
        D3DDevice_SetScissorRect(g_device, &g_device->scissorRect);
        GameFontRenderer_Unknown8_helper(matrix, min, max, uv + 2, uv, colour, aspect == 1.0f ? 0.0f : 240.0f, aspect);
        g_device->scissorTest = 0;
        D3DDevice_SetScissorRect(g_device, &g_device->scissorRect);
    }
    texture->Release();
}
} // namespace

// 0x822F3DD8. The Xbox sets the vtable, 96.0 and 1, and builds an empty debug-STL map.
GameFontRenderer::GameFontRenderer() = default;

// 0x822F3EB0 is the deleting form: the destructor and Mem_Free.
// 0x822F3F08. Clears the map and frees its head node and proxy, which std::map does itself.
GameFontRenderer::~GameFontRenderer() = default;

// 0x821BD0D8. Guarded static at 0x82E2E114; its atexit handler (0x82D00848) runs the destructor.
GameFontRenderer* UISystem_Get()
{
    static GameFontRenderer s_fontRenderer;
    return &s_fontRenderer;
}

// 0x822F3FA0
int32_t GameFontRenderer_Init(GameFontRenderer* renderer, float dotsPerInch)
{
    renderer->dotsPerInch = dotsPerInch;
    char metafontPath[kFontCachePathLength];
    char precachePath[kFontCachePathLength];
    GameFont_GetCachePaths(g_languageIndex, metafontPath, precachePath);
    if (FontCache_Startup(metafontPath) < 0)
        return kFail;
    D3DDevice* const device = g_device;
    if (!device)
        return kFail;

    renderer->fontCache = FontCache_CreateGlyphCache(1920, 1920, device, 48, 48);
    FontCache_SetGlyphCache(device, renderer->fontCache);
    FontCacheFiles_Load();
    renderer->fonts.clear();
    GameFontRenderer_Precache(renderer, precachePath);
    return 0;
}

// 0x822F40A8
void GameFontRenderer_Term(GameFontRenderer* renderer)
{
    while (g_fontReadsInFlight > 0)
        platform::SleepAlertable(1);
    GameFontRenderer_Term_helper_82BED0A0();
    GameFontRenderer_Term_helper(renderer->fontCache);
    GameFontRenderer_Term_helper_82BECF58();
    FontCacheFiles_Close();
}

// 0x822F4198
int32_t GameFontRenderer_GetCaps(GameFontRenderer* renderer, uint32_t* caps)
{
    if (caps)
    {
        if (renderer->capsMode == 0)
            *caps = 2;
        else if (renderer->capsMode == 1)
            *caps = 3;
    }
    return 0;
}

// 0x822F41C8. The typeface's name is a FontCache font's number.
int32_t GameFontRenderer_CreateFont(GameFontRenderer* renderer, const XuiTypeface* typeface, float size, uint32_t,
                                    int32_t, void** font)
{
    static_assert(sizeof(wchar_t) == sizeof(char16_t));
    const auto index = static_cast<uint8_t>(_wtoi(reinterpret_cast<const wchar_t*>(typeface->name)));
    if (!FontCache_GetFont(index))
        return kFail;

    auto* const record = static_cast<GameFont*>(FontCache_Alloc(sizeof(GameFont)));
    record->index = index;
    record->size = renderer->dotsPerInch * size * kInchesPerPoint;
    auto key = static_cast<uint32_t>(renderer->fonts.size());
    while (renderer->fonts.contains(key))
        ++key;
    renderer->fonts.insert({key, record});
    *font = reinterpret_cast<void*>(static_cast<uintptr_t>(key));
    return 0;
}

// 0x822F42D8
void GameFontRenderer_ReleaseFont(GameFontRenderer* renderer, void* font)
{
    const auto found = renderer->fonts.find(KeyOf(font));
    if (found == renderer->fonts.end())
        return;
    FontCache_Free(found->second);
    renderer->fonts.erase(found);
}

// 0x822F4380
int32_t GameFontRenderer_GetFontMetrics(GameFontRenderer* renderer, void* font, XuiFontMetrics* metrics)
{
    if (!metrics)
        return kInvalidArg;
    const GameFont* const record = FindFont(renderer, font);
    if (!record)
        return kInvalidArg;

    const float lineHeight = GameFontRenderer_util_82BEB618(FontCache_GetFont(record->index));
    const float scaled = lineHeight * (record->size / lineHeight);
    metrics->lineHeight = std::ceil(scaled * 1.1f);
    metrics->unk10 = std::ceil(scaled);
    metrics->unk0C = std::ceil(scaled);
    metrics->ascent = std::ceil(scaled);
    metrics->unk14 = metrics->unk0C;
    metrics->descent = 0.0f;
    return 0;
}

// 0x822F44C0. A glyph the cache doesn't know yet is measured from its file, and asked for.
int32_t GameFontRenderer_GetCharMetrics(GameFontRenderer* renderer, void* font, char16_t character,
                                        XuiCharMetrics* metrics)
{
    if (!metrics)
        return kInvalidArg;
    const GameFont* const record = FindFont(renderer, font);
    if (!record)
        return kFail;
    const FontCacheFont* const cacheFont = FontCache_GetFont(record->index);
    if (!cacheFont)
        return kFail;

    const FontCacheKey key = MakeKey(cacheFont, character);
    const float scale = ScaleOf(record, key);
    const FontCacheGlyph* const glyph = GameFontRenderer_util_82BEB1B0(renderer->fontCache, &key);
    const FontCacheWidths widths = glyph && glyph->state != kGlyphMissing
                                       ? FontCacheWidths{glyph->a, glyph->b, glyph->c}
                                       : GameFontRenderer_util_82BEB518(&key);
    const int32_t advance = widths.a + widths.b + widths.c;
    metrics->minX = std::floor(static_cast<float>(widths.a) * scale);
    metrics->minY = 0.0f;
    metrics->maxX = std::floor(static_cast<float>(std::max<int32_t>(widths.b, advance)) * scale);
    metrics->maxY = std::ceil(GameFontRenderer_util_82BEB618(cacheFont) * scale);
    metrics->advance = std::floor(static_cast<float>(advance) * scale);
    if (!glyph)
        GameFontRenderer_util_82BEC7B8(renderer->fontCache, key);
    return 0;
}

// 0x822F47E8
int32_t GameFontRenderer_Unknown8(GameFontRenderer* renderer, void* font, GameFontChar* characters, uint32_t count,
                                  const D3DRect* rect, void* dc, const Matrix44* matrix)
{
    if (!dc)
        return kInvalidArg;
    if (!count)
        return 0;
    D3DDevice* device = nullptr;
    if (XuiDC_GetD3DDevice(dc, &device) < 0 || !device)
        return kInvalidArg;
    FontCache_Update(renderer->fontCache);
    const GameFont* const record = characters ? FindFont(renderer, font) : nullptr;
    const FontCacheFont* const cacheFont = record ? FontCache_GetFont(record->index) : nullptr;
    if (!cacheFont)
    {
        D3DDevice_Release(device);
        return kInvalidArg;
    }

    D3DRect clip = *rect;
    bool hasButtons = false;
    if (!PlaceGlyphs(renderer, record, cacheFont, characters, count, &clip, &hasButtons))
    {
        FontCache_Update(renderer->fontCache);
        D3DDevice_Release(device);
        return 1;
    }

    // A character from each of the font's two files gives that file's scale.
    const float aspect = g_currentCamera->viewportAspect;
    const float scale = ScaleOf(record, MakeKey(cacheFont, u'L'));
    const float scale2 = ScaleOf(record, MakeKey(cacheFont, 0x8341));
    if (hasButtons)
    {
        for (uint32_t i = 0; i < count; ++i)
        {
            GameFontChar& c = characters[i];
            if (c.character < kFirstCustomGlyph || c.character >= kEndButtonGlyph)
                continue;
            DrawButton(c, clip, matrix, aspect);
            c.character = u' ';
        }
    }
    GameFontRenderer_util_82BF2EA8(device, renderer->fontCache, cacheFont, 0.01f, kFontFilterWeights, scale, scale, scale2,
                                   scale2, characters, count, matrix, &clip, &unk_821073DC, &unk_821073E0, 1);
    D3DDevice_Release(device);
    return 0;
}

// 0x822F4EE8
void GameFont_GetCachePaths(int32_t language, char* metafontPath, char* precachePath)
{
    const char* metafont = "GAME:\\xuifontcachemeta\\metafont_russian.ini"; // 0, 2 to 7 and 12 to 18
    const char* precache = "GAME:\\xuifontcachemeta\\precache_russian.ini";
    switch (language)
    {
    case 8:
        metafont = "GAME:\\xuifontcachemeta\\metafont_korean.ini";
        precache = "GAME:\\xuifontcachemeta\\precache_korean.ini";
        break;
    case 9:
        metafont = "GAME:\\xuifontcachemeta\\metafont_tradchinese.ini";
        precache = "GAME:\\xuifontcachemeta\\precache_tradchinese.ini";
        break;
    case 10:
        metafont = "GAME:\\xuifontcachemeta\\metafont_simpchinese.ini";
        precache = "GAME:\\xuifontcachemeta\\precache_simpchinese.ini";
        break;
    case 11:
        metafont = "GAME:\\xuifontcachemeta\\metafont_japanese.ini";
        precache = "GAME:\\xuifontcachemeta\\precache_japanese.ini";
        break;
    default:
        if (language == 1 || language > 18)
        {
            metafont = "GAME:\\xuifontcachemeta\\metafont_euro.ini";
            precache = "GAME:\\xuifontcachemeta\\precache_euro.ini";
        }
        break;
    }
    String_CopyTruncated(metafontPath, kFontCachePathLength, metafont);
    String_CopyTruncated(precachePath, kFontCachePathLength, precache);
}

// 0x822F51F8. Asks for the glyphs of a file's big-endian UTF-16 text, and makes the cache's memory pools.
int32_t GameFontRenderer_Precache(GameFontRenderer* renderer, const char* path)
{
    constexpr uint32_t kMaxCharacters = 1599;
    const FontCacheFont* const font = FontCache_GetFont(0);
    void* const file = platform::FileOpen(path, platform::FileMode::Read);
    if (!file)
        return 0;

    const uint32_t size = platform::FileSize(file);
    FontCache_CreatePools(size / 2);
    char16_t text[kMaxCharacters + 1];
    const uint32_t wanted = std::min<uint32_t>(size, kMaxCharacters * sizeof(char16_t));
    uint32_t bytesRead = 0;
    platform::FileOp op;
    platform::FileOpBegin(&op, 0);
    const bool started = platform::FileRead(file, text, wanted, &bytesRead, &op) ||
                         platform::LastError() == 997; // ERROR_IO_PENDING
    if (started)
    {
        platform::FileOpEnd(&op);
        const uint32_t count = wanted / sizeof(char16_t);
        for (uint32_t i = 0; i < count; ++i)
            text[i] = static_cast<char16_t>(text[i] << 8 | text[i] >> 8);
        text[count] = u'\0';
        if (count)
            GameFontRenderer_Precache_helper(renderer->fontCache, text, font);
    }
    platform::FileClose(file);
    return 0;
}

// 0x822E0B88
void GameFontRenderer_Unknown8_helper(const Matrix44* matrix, const float* min, const float* max, const float* uvMax,
                                      const float* uvMin, uint32_t colour, float offset, float aspect)
{
    g_device->vertexDeclaration = g_position2ColourTextureDecl;
    g_device->dirtyStates |= 0x80000;
    D3DDevice_SetVertexShader(g_device, g_textureNormaliseVertexShader);
    D3DDevice_SetPixelShader(g_device, g_texturePixelShader);
    GameFontRenderer_Unknown8_helper_822E94D8(matrix, min, max, uvMax, uvMin, colour, offset, aspect);
}

// 0x822E94D8. The shader's constants bring the display's pixels to clip space.
void GameFontRenderer_Unknown8_helper_822E94D8(const Matrix44* matrix, const float* min, const float* max,
                                               const float* uvMax, const float* uvMin, uint32_t colour, float offset,
                                               float aspect)
{
    Matrix44 display;
    if (!matrix)
    {
        // The Xbox multiplies this by an identity world matrix first.
        const auto width = static_cast<float>(g_displaySettings.width);
        const auto height = static_cast<float>(g_displaySettings.height);
        matrix = GameFontRenderer_Unknown8_helper_829FB670(&display, 0.0f, height, 0.0f, width, -100.0f, 100.0f);
    }
    Matrix44 transposed;
    Matrix4_Transpose(&transposed.r[0].x, &matrix->r[0].x);
    D3DDevice* const device = g_device;
    D3DDevice_SetVertexShaderConstantF(device, 0, &transposed.r[0].x, 4, 1ull << 63);

    device->vertexConstant6[0] = offset * -0.0013888889f;
    device->vertexConstant6[1] = aspect;
    device->vertexConstant6[2] = 0.0f;
    device->vertexConstant6[3] = 0.0f;
    device->vertexConstant5[0] = 2.0f / static_cast<float>(g_displaySettings.width);
    device->vertexConstant5[1] = static_cast<float>(g_displaySettings.width) * 0.5f;
    device->vertexConstant5[2] = 2.0f / static_cast<float>(g_displaySettings.height);
    device->vertexConstant5[3] = static_cast<float>(g_displaySettings.height) * 0.5f;
    device->dirtyVertexConstants |= 1ull << 62;

    struct Vertex
    {
        float x;
        float y;
        uint32_t colour;
        float u;
        float v;
    };
    const uint32_t argb = std::rotr(colour, 8);
    auto* const vertices = static_cast<Vertex*>(D3DDevice_BeginVertices(device, 13, 4, sizeof(Vertex)));
    if (!vertices)
        return;
    vertices[0] = {min[0], max[1], argb, uvMin[0], uvMax[1]};
    vertices[1] = {max[0], max[1], argb, uvMax[0], uvMax[1]};
    vertices[2] = {max[0], min[1], argb, uvMax[0], uvMin[1]};
    vertices[3] = {min[0], min[1], argb, uvMin[0], uvMin[1]};
    device->commandPosition = device->verticesEnd;
}

// 0x829FB670. An orthographic projection looking down -z.
Matrix44* GameFontRenderer_Unknown8_helper_829FB670(Matrix44* out, float top, float bottom, float left, float right,
                                                    float nearZ, float farZ)
{
    const float inverseWidth = 1.0f / (right - left);
    const float inverseHeight = 1.0f / (top - bottom);
    const float inverseDepth = 1.0f / (farZ - nearZ);
    out->r[0] = {inverseWidth * 2.0f, 0.0f, 0.0f, 0.0f};
    out->r[1] = {0.0f, inverseHeight * 2.0f, 0.0f, 0.0f};
    out->r[2] = {0.0f, 0.0f, -inverseDepth, 0.0f};
    out->r[3] = {-((left + right) * inverseWidth), -((top + bottom) * inverseHeight), -(inverseDepth * nearZ), 1.0f};
    return out;
}
