#pragma once

#include <SDL3/SDL_render.h>

#include <cstdint>
#include <map>
#include <string>
#include <utility>
#include <vector>

#include "install/gui/canvas.h"

namespace install
{
// The canvas on an SDL renderer, in the program's own font.
class SdlCanvas : public Canvas
{
public:
    ~SdlCanvas() override;
    bool Open(SDL_Renderer* renderer); // before it's destroyed, the canvas has to be
    void Begin();                      // fits the frame into the window
    void End();
    Point FramePoint(float x, float y) const; // of a pixel, as of the last Begin

    Box Visible() const override;
    void Fill(const Box& box, float radius, const Colour& colour) override;
    void Outline(const Box& box, float radius, float width, const Colour& colour) override;
    void Triangle(Point a, Point b, Point c, const Colour& colour) override;
    void Text(std::string_view utf8, float size, const Box& box, TextPlace place, const Colour& colour) override;
    float TextWidth(std::string_view utf8, float size) override;
    void Draw(Picture picture, Point middle, float degrees, bool isMirroredX, bool isMirroredY) override;

private:
    static constexpr size_t kPictureCount = static_cast<size_t>(Picture::Count);

    // A point of a shape's edge in pixels, and which way is out.
    struct Edge
    {
        Point place;
        Point out;
    };
    // The shape's edge moved out by so many pixels, and how solid it is there.
    struct Ring
    {
        float out;
        float alpha;
    };
    struct Line // of text
    {
        SDL_Texture* texture = nullptr;
        int width = 0;
        int height = 0;
        uint64_t frame = 0; // that it was last drawn in
    };

    bool LoadPicture(size_t index);
    Point Pixel(Point place) const;
    std::vector<Edge> RoundedEdge(const Box& box, float radius) const;
    void DrawRings(const std::vector<Edge>& edge, const std::vector<Ring>& rings, const Colour& colour, bool isFilled);
    const Line& LineOf(const std::string& utf8, float size);

    SDL_Renderer* target = nullptr;
    SDL_Texture* pictures[kPictureCount] = {};
    std::map<std::pair<std::string, float>, Line> lines;
    uint64_t frame = 0;
    float scale = 1.0f;
    Point origin; // the frame's top left, in pixels
    Box visible;
};
} // namespace install
