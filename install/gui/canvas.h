#pragma once

#include <cstdint>
#include <string_view>

namespace install
{
constexpr float kFrameWidth = 1920.0f;
constexpr float kFrameHeight = 1080.0f;

struct Point
{
    float x = 0.0f;
    float y = 0.0f;
};

struct Box
{
    float left = 0.0f;
    float top = 0.0f;
    float right = 0.0f;
    float bottom = 0.0f;

    bool Has(Point p) const { return p.x >= left && p.x < right && p.y >= top && p.y < bottom; }
};

struct Colour
{
    float red, green, blue, alpha;
};

enum class Picture
{
    Background,
    Logo,
    TopGear,
    MiddleGear,
    CornerGear,
    Count,
};

enum class TextPlace
{
    Left, // on one line, centred from top to bottom
    Right,
    Paragraph, // from the top left, on as many lines as it takes
};

// What the menu is drawn on. Everything is in units of a 1920 x 1080 frame, which is as large as fits in the window.
class Canvas
{
public:
    virtual ~Canvas() = default;

    virtual Box Visible() const = 0; // all of the window, so at least the frame
    virtual void Fill(const Box& box, float radius, const Colour& colour) = 0;
    virtual void Outline(const Box& box, float radius, float width, const Colour& colour) = 0;
    virtual void Triangle(Point a, Point b, Point c, const Colour& colour) = 0;
    virtual void Text(std::string_view utf8, float size, const Box& box, TextPlace place, const Colour& colour) = 0;
    virtual float TextWidth(std::string_view utf8, float size) = 0;
    // At its own size, turned clockwise about its middle.
    virtual void Draw(Picture picture, Point middle, float degrees, bool isMirroredX, bool isMirroredY) = 0;
};
} // namespace install
