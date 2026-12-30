#include "scripting/script_draw.h"

#include <algorithm>
#include <cmath>
#include <map>
#include <memory>
#include <string_view>

#include "game/app.h"
#include "game/display.h"
#include "game/engine.h"
#include "game/font_renderer.h"
#include "game/global_shaders.h"
#include "game/loading_screen.h"
#include "game/picture_texture.h"
#include "libraries/d3d.h"
#include "platform/storage.h"
#include "scripting/script_lua.h"
#include "scripting/script_mod.h"

namespace scripting
{
namespace
{
constexpr float kFontSize = 12.0f;
constexpr float kUsualTextHeight = 24.0f;
constexpr uint32_t kWhite = 0xFFFFFFFF;

struct Picture // never freed, as pictures on their way to the screen may still show it
{
    std::vector<uint8_t> texels;
    D3DTexture* texture = nullptr;
    std::filesystem::file_time_type written;
};

D3DViewport s_viewport; // from before Draw_Begin

void* TheFont()
{
    static void* font = nullptr;
    if (!font)
    {
        const XuiTypeface typeface{u"Common Arial", u"assetMan://aid_xuifont_common_arial", nullptr, 0.0f, nullptr};
        GameFontRenderer_CreateFont(UISystem_Get(), &typeface, kFontSize, 0, 0, &font);
    }
    return font;
}

D3DTexture* PlainTexture()
{
    static std::vector<uint8_t> texels;
    static D3DTexture* const texture = PictureTexture_MakePlain(&texels);
    return texture;
}

// Null when the file isn't a picture. A changed file is read again.
D3DTexture* FindPicture(const std::filesystem::path& path)
{
    static std::map<std::filesystem::path, std::unique_ptr<Picture>> s_pictures;
    std::error_code error;
    const auto written = std::filesystem::last_write_time(path, error);
    std::unique_ptr<Picture>& picture = s_pictures[path];
    if (picture && picture->written == written)
        return picture->texture;
    static_cast<void>(picture.release());
    picture = std::make_unique<Picture>();
    picture->written = written;
    std::vector<uint8_t> file;
    if (platform::ReadWholeFile(path.string(), &file))
        picture->texture = PictureTexture_Make(file, &picture->texels);
    return picture->texture;
}

void SetColourWrite(uint32_t value)
{
    D3DDevice* const device = g_device;
    device->colourWriteMask = value;
    device->colourWriteMasks = (device->colourWriteMasks & ~0xFu) | (device->renderTarget ? value : 0u);
    device->dirtyStates |= 1ull << 37;
}

void RunText(const DrawCommand& command)
{
    GameFontRenderer* const renderer = UISystem_Get();
    void* const font = TheFont();
    const float scale = command.height / kFontSize;
    const uint32_t argb = command.colour << 24 | command.colour >> 8;
    std::vector<GameFontChar> letters;
    letters.reserve(command.text.size());
    float x = 0.0f;
    for (const char16_t letter : command.text)
    {
        XuiCharMetrics metrics{};
        GameFontRenderer_GetCharMetrics(renderer, font, letter, &metrics);
        letters.push_back(GameFontChar{letter, 0x401, argb, x, command.y / scale});
        x += metrics.advance;
    }
    const float share = command.align == DrawAlign::Left ? 0.0f : command.align == DrawAlign::Centre ? 0.5f : 1.0f;
    for (GameFontChar& letter : letters)
        letter.x += command.x / scale - x * share;
    Matrix44 matrix;
    const float toPixels = scale * Layout_PixelsPerUnit();
    Common_util_826FE018(&matrix, toPixels, toPixels, 1.0f);
    const D3DRect whole{0, 0, static_cast<int32_t>(Layout_Width()) + 1, static_cast<int32_t>(kLayoutHeight)};
    GameFontRenderer_Unknown8(renderer, font, letters.data(), static_cast<uint32_t>(letters.size()), &whole,
                              g_app->deviceContext, &matrix);
}

void RunQuad(const DrawCommand& command)
{
    constexpr float kFrom[2] = {0.0f, 0.0f};
    constexpr float kTo[2] = {1.0f, 1.0f};
    const float pixels = Layout_PixelsPerUnit();
    const float min[2] = {command.x * pixels, command.y * pixels};
    const float max[2] = {(command.x + command.width) * pixels, (command.y + command.height) * pixels};
    D3DDevice_SetTexture(g_device, 0, command.texture, 1ull << 31);
    g_device->vertexDeclaration = g_position2ColourTextureDecl;
    g_device->dirtyStates |= 0x80000;
    D3DDevice_SetVertexShader(g_device, g_vertexShaders[0]); // "modulatetexturediffuse"
    D3DDevice_SetPixelShader(g_device, g_textureDiffusePixelShader);
    GameFontRenderer_Unknown8_helper_822E94D8(nullptr, min, max, kTo, kFrom, command.colour, 0.0f, 1.0f);
}

DrawList& ListOf(lua_State* state)
{
    constexpr size_t kMost = 20000;
    DrawList& list = ScriptMod::Of(state).drawing;
    if (list.size() >= kMost)
        luaL_error(state, "that's more than %d things to draw in one update", static_cast<int>(kMost));
    return list;
}

int DrawText(lua_State* state)
{
    static const char* const kAligns[] = {"left", "centre", "right", "center", nullptr};
    constexpr float kSmallest = 4.0f;
    constexpr float kLargest = 400.0f;
    lua_settop(state, 4);
    size_t length = 0;
    const char* const text = luaL_tolstring(state, 1, &length);
    const float x = CheckFloat(state, 2);
    const float y = CheckFloat(state, 3);
    const float height = std::clamp(OptionFloat(state, 4, "size", kUsualTextHeight), kSmallest, kLargest);
    const uint32_t colour = OptionColour(state, 4, kWhite);
    int align = 0;
    if (PushOption(state, 4, "align"))
        align = luaL_checkoption(state, lua_gettop(state), nullptr, kAligns);
    DrawList& list = ListOf(state);
    std::string_view rest(text, length);
    for (float line = y; !rest.empty(); line += height * 1.2f)
    {
        const size_t end = std::min(rest.find('\n'), rest.size());
        list.push_back(Draw_Text(rest.substr(0, end), x, line, height, colour));
        list.back().align = align == 3 ? DrawAlign::Centre : static_cast<DrawAlign>(align);
        rest.remove_prefix(std::min(end + 1, rest.size()));
    }
    return 0;
}

int DrawRect(lua_State* state)
{
    const float x = CheckFloat(state, 1);
    const float y = CheckFloat(state, 2);
    const float width = CheckFloat(state, 3);
    const float height = CheckFloat(state, 4);
    const uint32_t colour = lua_isnoneornil(state, 5) ? kWhite : CheckColour(state, 5);
    ListOf(state).push_back(Draw_Rect(x, y, width, height, colour));
    return 0;
}

int DrawImage(lua_State* state)
{
    const std::filesystem::path path = ScriptMod::Of(state).FileInFolder(CheckText(state, 1));
    D3DTexture* const texture = path.empty() ? nullptr : FindPicture(path);
    if (!texture)
        return luaL_error(state, "'%s' isn't a PNG, JPEG or BMP file in the mod's scripts folder", lua_tostring(state, 1));
    const float x = CheckFloat(state, 2);
    const float y = CheckFloat(state, 3);
    const auto width = lua_isnoneornil(state, 4) ? static_cast<float>(texture->width) : CheckFloat(state, 4);
    const auto height = lua_isnoneornil(state, 5)
                            ? width * static_cast<float>(texture->height) / static_cast<float>(texture->width)
                            : CheckFloat(state, 5);
    const uint32_t colour = lua_isnoneornil(state, 6) ? kWhite : CheckColour(state, 6);
    ListOf(state).push_back({x, y, width, height, colour, texture, DrawAlign::Left, {}});
    return 0;
}

int TextWidth(lua_State* state)
{
    const std::u16string text = Widen(CheckText(state, 1));
    const float height = lua_isnoneornil(state, 2) ? kUsualTextHeight : CheckFloat(state, 2);
    lua_pushnumber(state, Draw_TextWidth(text, height));
    return 1;
}

int GetWidth(lua_State* state)
{
    lua_pushnumber(state, Layout_Width());
    return 1;
}

int GetHeight(lua_State* state)
{
    lua_pushinteger(state, kLayoutHeight);
    return 1;
}

constexpr Property kProperties[] = {{"width", GetWidth, nullptr}, {"height", GetHeight, nullptr}, {}};
constexpr luaL_Reg kFunctions[] = {
    {"text", DrawText}, {"rect", DrawRect}, {"image", DrawImage}, {"text_width", TextWidth}, {nullptr, nullptr},
};
} // namespace

void OpenDrawing(lua_State* state)
{
    PushSpace(state, kProperties, kFunctions, "denut.draw");
}

float Draw_TextWidth(const std::u16string& text, float height)
{
    float width = 0.0f;
    for (const char16_t letter : text)
    {
        XuiCharMetrics metrics{};
        GameFontRenderer_GetCharMetrics(UISystem_Get(), TheFont(), letter, &metrics);
        width += metrics.advance;
    }
    return width * height / kFontSize;
}

DrawCommand Draw_Text(std::string_view text, float x, float y, float height, uint32_t colour)
{
    return {x, y, 0.0f, height, colour, nullptr, DrawAlign::Left, Widen(text)};
}

DrawCommand Draw_Rect(float x, float y, float width, float height, uint32_t colour)
{
    return {x, y, width, height, colour, PlainTexture(), DrawAlign::Left, {}};
}

void Draw_Begin()
{
    D3DDevice* const device = g_device;
    SetColourWrite(7);
    device->depthEnabled = 0;
    device->depthStencil &= ~2u;
    device->dirtyStates |= 0x20800;
    D3DDevice_SetStateBit31(device, 1);
    device->alphaTest &= ~8u;
    device->dirtyStates |= 0x40200;
    D3DDevice_SetStateBits5(device, 0);
    D3DDevice_SetStateBits0(device, 6);
    D3DDevice_SetStateBits8(device, 7);
    D3DDevice_GetViewport(device, &s_viewport);
    const D3DViewport whole{0, 0, g_displaySettings.width, g_displaySettings.height, 0.0f, 1.0f};
    D3DDevice_SetViewport(device, &whole);
}

void Draw_Run(const DrawList& list)
{
    for (const DrawCommand& command : list)
    {
        if (command.texture)
            RunQuad(command);
        else
            RunText(command);
    }
}

void Draw_End()
{
    D3DDevice_SetTexture(g_device, 0, nullptr, 1ull << 31);
    D3DDevice_SetViewport(g_device, &s_viewport);
    SetColourWrite(15);
}
} // namespace scripting
