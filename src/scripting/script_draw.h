#pragma once

#include <cstdint>
#include <string>
#include <vector>

struct D3DTexture;
struct lua_State;

// What scripts draw over the picture. They do it once an update; every picture until the next one shows it again.
namespace scripting
{
enum class DrawAlign : uint8_t
{
    Left,
    Centre,
    Right,
};

struct DrawCommand
{
    float x; // in the layout's units: the picture is 720 of them high
    float y;
    float width; // a text's come from its letters
    float height;
    uint32_t colour;     // 0xRRGGBBAA
    D3DTexture* texture; // null for a text
    DrawAlign align;
    std::u16string text;
};
using DrawList = std::vector<DrawCommand>;

void OpenDrawing(lua_State* state); // pushes denut.draw

void Draw_Begin(); // sets the device up for lists, and Draw_End puts it back
void Draw_Run(const DrawList& list);
void Draw_End();

float Draw_TextWidth(const std::u16string& text, float height);
DrawCommand Draw_Text(std::string_view text, float x, float y, float height, uint32_t colour);
DrawCommand Draw_Rect(float x, float y, float width, float height, uint32_t colour);
} // namespace scripting
