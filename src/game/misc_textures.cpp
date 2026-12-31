#include "game/misc_textures.h"

#include <cstring>

#include "core/asset_id.h"
#include "core/io/file_requests.h"
#include "core/math.h"
#include "game/camera.h"
#include "game/display.h"
#include "game/draw_context.h"
#include "game/hud_draw.h"
#include "game/render_frame.h"
#include "game/text.h"
#include "libraries/d3d.h"

char g_watermarkText[128];         // 0x82DF09E0
int32_t g_watermarkLastCharacter;  // 0x82DF0A60
char g_bannerText[0x84];           // 0x82DF0A64
TextureRecord* g_watermarkTexture; // 0x82DF0AE8
float g_watermarkTwoOverWidth;     // 0x82DF0AEC
float g_watermarkOneOverWidth;     // 0x82DF0AF0
int32_t g_watermarkLeft;           // 0x82DF0AF4
int32_t g_watermarkRight;          // 0x82DF0AF8
int32_t g_watermarkTop;            // 0x82DF0AFC
int32_t g_watermarkBottom;         // 0x82DF0B00

// 0x822ECC20
void MiscTextures_Init()
{
    static const AssetId s_watermarkTextureId = AssetId_FromName("aid_texture_common_misc_blackwhiteblock", 0); // 0x82E294C8
    g_watermarkTexture = static_cast<TextureRecord*>(Asset_Get(&s_watermarkTextureId, 0));
    g_watermarkTwoOverWidth = 2.0f / static_cast<float>(TextureRecord_GetWidth(g_watermarkTexture));
    const uint16_t width = TextureRecord_GetWidth(g_watermarkTexture);
    g_watermarkLeft = 4;
    g_watermarkRight = (static_cast<int32_t>(g_displaySettings.width) - 6) / 2;
    g_watermarkTop = 4;
    g_watermarkOneOverWidth = 1.0f / static_cast<float>(width);
    g_watermarkBottom = (static_cast<int32_t>(g_displaySettings.height) - 6) / 2;
}

namespace
{
// A float from the seed's low 23 bits, from 0 up to 1.
float UnitFromBits(uint32_t seed)
{
    const uint32_t bits = (seed & 0x7FFFFF) | 0x3F800000;
    float value;
    std::memcpy(&value, &bits, sizeof(value));
    return value - 1.0f;
}

// Space is 10, the terminator 38, digits 0 to 9 and letters 11 on; anything else is 0xFF and skipped.
uint8_t WatermarkCode(char character)
{
    if (character >= 'a' && character <= 'z')
        character = static_cast<char>(character - 32);
    if (character == ' ')
        return 10;
    if (character == 0)
        return 38;
    if (character >= '0' && character <= '9')
        return static_cast<uint8_t>(character - '0');
    if (character >= 'A' && character <= 'Z')
        return static_cast<uint8_t>(character - 'A' + 11);
    return 0xFF;
}
} // namespace

// 0x822ED0C0. The blocks' places come from a generator seeded with 1234567890 each call. The Xbox also copies
// g_watermarkTwoOverWidth and g_watermarkOneOverWidth into a static once (flt_82E294CC), which nothing reads.
void Watermark_Draw()
{
    struct Vertex
    {
        float x, y;
        uint32_t color;
        float u, v;
    };
    constexpr uint32_t kQuadList = 13;
    constexpr uint32_t kWhite = 0xFFFFFFFF;

    Text_DrawDiagonalBanner(g_bannerText);
    uint32_t seed = 1234567890;
    Render_BeginScreenDraw();
    TextureRecord_BindFrame(g_watermarkTexture, 0, 0);
    const Matrix44 constants = Matrix44_Transpose(g_projectionMatrix);
    D3DDevice_SetVertexShaderConstantF(g_device, 0, &constants.r[0].x, 4, 1ull << 63);

    for (int32_t i = 0; i < g_watermarkLastCharacter + 1; ++i)
    {
        const uint8_t code = WatermarkCode(g_watermarkText[i]);
        if (code == 0xFF)
            continue;
        D3DDevice* const device = g_device;
        auto* const vertices = static_cast<Vertex*>(D3DDevice_BeginVertices(device, kQuadList, 72, sizeof(Vertex)));
        if (!vertices)
            continue;
        for (int32_t bit = 0; bit < 6; ++bit)
        {
            const bool set = (code >> bit) & 1;
            for (int32_t block = 0; block < 3; ++block)
            {
                seed = seed * 1664525 + 1013904223;
                const float across = UnitFromBits(seed);
                seed = seed * 1664525 + 1013904223;
                const float down = UnitFromBits(seed);
                const auto column = static_cast<int32_t>(static_cast<float>(g_watermarkRight - g_watermarkLeft) * across +
                                                         static_cast<float>(g_watermarkLeft));
                const auto row = static_cast<int32_t>(static_cast<float>(g_watermarkBottom - g_watermarkTop) * down +
                                                      static_cast<float>(g_watermarkTop));
                const float centerX = static_cast<float>(column) * 2.0f - 0.5f;
                const float top = static_cast<float>(row) * 2.0f - 0.5f;
                const float bottom = top + 1.0f;
                const float left = set ? centerX - 1.0f : centerX + 1.0f;
                const float right = set ? centerX + 1.0f : centerX - 1.0f;
                Vertex* const quad = vertices + (bit * 3 + block) * 4;
                quad[0] = Vertex{left, bottom, kWhite, 0.0f, 1.0f};
                quad[1] = Vertex{right, bottom, kWhite, 1.0f, 1.0f};
                quad[2] = Vertex{right, top, kWhite, 1.0f, 0.0f};
                quad[3] = Vertex{left, top, kWhite, 0.0f, 0.0f};
            }
        }
        device->commandPosition = device->verticesEnd;
    }
    Render_EndScreenDraw();
}
