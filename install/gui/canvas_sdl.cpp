#include "install/gui/canvas_sdl.h"

#include <stb_image.h>

#include <algorithm>
#include <cmath>
#include <iterator>
#include <memory>

#include "install/gui/resources.h"
#include "platform/embedded.h"
#include "platform/letters.h"

namespace install
{
namespace
{
using platform::letters::Face;

constexpr float kPi = 3.14159265f;
constexpr float kSoftness = 0.5f; // how far from its edge a shape starts to fade, in pixels
constexpr uint64_t kKeptFrames = 120;
constexpr uint16_t kResources[] = {kBackgroundPicture, kLogoPicture, kTopGearPicture, kMiddleGearPicture,
                                   kCornerGearPicture};

// Pixels with their colours multiplied by the alpha, red first.
SDL_Texture* MakeTexture(SDL_Renderer* target, int width, int height, const uint8_t* pixels)
{
    SDL_Texture* const texture =
        SDL_CreateTexture(target, SDL_PIXELFORMAT_RGBA32, SDL_TEXTUREACCESS_STATIC, width, height);
    if (!texture)
        return nullptr;
    SDL_UpdateTexture(texture, nullptr, pixels, width * 4);
    SDL_SetTextureBlendMode(texture, SDL_BLENDMODE_BLEND_PREMULTIPLIED);
    return texture;
}
} // namespace

static_assert(std::size(kResources) == static_cast<size_t>(Picture::Count));

SdlCanvas::~SdlCanvas()
{
    for (SDL_Texture* const picture : pictures)
        SDL_DestroyTexture(picture);
    for (const auto& [key, line] : lines)
        SDL_DestroyTexture(line.texture);
}

bool SdlCanvas::Open(SDL_Renderer* renderer)
{
    target = renderer;
    for (size_t i = 0; i < kPictureCount; ++i)
    {
        if (!LoadPicture(i))
            return false;
    }
    return true;
}

bool SdlCanvas::LoadPicture(size_t index)
{
    const std::span<const uint8_t> file = platform::EmbeddedFile(kResources[index]);
    int width = 0;
    int height = 0;
    int channels = 0;
    const std::unique_ptr<stbi_uc, void (*)(void*)> pixels(
        stbi_load_from_memory(file.data(), static_cast<int>(file.size()), &width, &height, &channels, 4),
        stbi_image_free);
    if (!pixels)
        return false;
    const size_t count = static_cast<size_t>(width) * static_cast<size_t>(height);
    for (size_t i = 0; i < count; ++i)
    {
        stbi_uc* const pixel = pixels.get() + i * 4;
        for (int k = 0; k < 3; ++k)
            pixel[k] = static_cast<stbi_uc>((pixel[k] * pixel[3] + 127) / 255);
    }
    pictures[index] = MakeTexture(target, width, height, pixels.get());
    return pictures[index] != nullptr;
}

void SdlCanvas::Begin()
{
    int width = 0;
    int height = 0;
    SDL_GetCurrentRenderOutputSize(target, &width, &height);
    const auto across = static_cast<float>(width);
    const auto down = static_cast<float>(height);
    scale = std::max(0.01f, std::min(across / kFrameWidth, down / kFrameHeight));
    origin = {(across - kFrameWidth * scale) / 2.0f, (down - kFrameHeight * scale) / 2.0f};
    const Point first = FramePoint(0.0f, 0.0f);
    const Point last = FramePoint(across, down);
    visible = {first.x, first.y, last.x, last.y};
    ++frame;
    SDL_SetRenderDrawColor(target, 0, 0, 0, 255);
    SDL_RenderClear(target);
}

void SdlCanvas::End()
{
    std::erase_if(lines,
                  [&](const auto& entry)
                  {
                      const bool isOld = frame - entry.second.frame > kKeptFrames;
                      if (isOld)
                          SDL_DestroyTexture(entry.second.texture);
                      return isOld;
                  });
    SDL_RenderPresent(target);
}

Point SdlCanvas::FramePoint(float x, float y) const
{
    return {(x - origin.x) / scale, (y - origin.y) / scale};
}

Point SdlCanvas::Pixel(Point place) const
{
    return {place.x * scale + origin.x, place.y * scale + origin.y};
}

Box SdlCanvas::Visible() const
{
    return visible;
}

// Clockwise from the top left corner.
std::vector<SdlCanvas::Edge> SdlCanvas::RoundedEdge(const Box& box, float radius) const
{
    const Point first = Pixel({box.left, box.top});
    const Point last = Pixel({box.right, box.bottom});
    const float round = std::clamp(radius * scale, 0.0f, std::max(0.0f, std::min(last.x - first.x, last.y - first.y) / 2.0f));
    const int steps = std::clamp(static_cast<int>(round), 1, 24);
    const Point middles[] = {{first.x + round, first.y + round},
                             {last.x - round, first.y + round},
                             {last.x - round, last.y - round},
                             {first.x + round, last.y - round}};
    std::vector<Edge> edge;
    for (int corner = 0; corner < 4; ++corner)
    {
        for (int i = 0; i <= steps; ++i)
        {
            const float angle = kPi * (1.0f + 0.5f * (static_cast<float>(corner) + static_cast<float>(i) / static_cast<float>(steps)));
            const Point out = {std::cos(angle), std::sin(angle)};
            edge.push_back({{middles[corner].x + out.x * round, middles[corner].y + out.y * round}, out});
        }
    }
    return edge;
}

// The space between each ring and the next, and with isFilled all that's inside the first one.
void SdlCanvas::DrawRings(const std::vector<Edge>& edge, const std::vector<Ring>& rings, const Colour& colour,
                          bool isFilled)
{
    const auto count = static_cast<int>(edge.size());
    std::vector<SDL_Vertex> vertices;
    std::vector<int> indices;
    for (const Ring& ring : rings)
    {
        for (const Edge& each : edge)
            vertices.push_back({{each.place.x + each.out.x * ring.out, each.place.y + each.out.y * ring.out},
                                {colour.red, colour.green, colour.blue, colour.alpha * ring.alpha},
                                {0.0f, 0.0f}});
    }
    for (int i = 2; isFilled && i < count; ++i)
        indices.insert(indices.end(), {0, i - 1, i});
    for (int ring = 0; ring + 1 < static_cast<int>(rings.size()); ++ring)
    {
        const int start = ring * count;
        for (int i = 0; i < count; ++i)
        {
            const int next = (i + 1) % count;
            indices.insert(indices.end(), {start + i, start + next, start + count + i, start + next, start + count + next,
                                           start + count + i});
        }
    }
    SDL_SetRenderDrawBlendMode(target, SDL_BLENDMODE_BLEND);
    SDL_RenderGeometry(target, nullptr, vertices.data(), static_cast<int>(vertices.size()), indices.data(),
                       static_cast<int>(indices.size()));
}

void SdlCanvas::Fill(const Box& box, float radius, const Colour& colour)
{
    DrawRings(RoundedEdge(box, radius), {{-kSoftness, 1.0f}, {kSoftness, 0.0f}}, colour, true);
}

void SdlCanvas::Outline(const Box& box, float radius, float width, const Colour& colour)
{
    const float half = std::max(width * scale / 2.0f, kSoftness);
    DrawRings(RoundedEdge(box, radius),
              {{-half - kSoftness, 0.0f}, {-half + kSoftness, 1.0f}, {half - kSoftness, 1.0f}, {half + kSoftness, 0.0f}},
              colour, false);
}

void SdlCanvas::Triangle(Point a, Point b, Point c, const Colour& colour)
{
    const Point corners[] = {Pixel(a), Pixel(b), Pixel(c)};
    const auto towards = [](Point from, Point to)
    {
        const float length = std::max(std::hypot(to.x - from.x, to.y - from.y), 1e-3f);
        return Point{(to.x - from.x) / length, (to.y - from.y) / length};
    };
    std::vector<Edge> edge;
    for (int i = 0; i < 3; ++i)
    {
        const Point before = towards(corners[i], corners[(i + 2) % 3]);
        const Point after = towards(corners[i], corners[(i + 1) % 3]);
        // The sides move out by one for each of the sine of half the corner's angle that the corner does.
        const Point in = towards({}, {before.x + after.x, before.y + after.y});
        const float sine = std::max(std::fabs(in.x * after.y - in.y * after.x), 0.2f);
        edge.push_back({corners[i], {-in.x / sine, -in.y / sine}});
    }
    DrawRings(edge, {{-kSoftness, 1.0f}, {kSoftness, 0.0f}}, colour, true);
}

// White, as the colour is only known when it's drawn. The size is in pixels.
const SdlCanvas::Line& SdlCanvas::LineOf(const std::string& utf8, float size)
{
    Line& line = lines[{utf8, size}];
    line.frame = frame;
    if (line.texture || utf8.empty())
        return line;
    const platform::letters::Cover cover = platform::letters::Draw(utf8, Face::Regular, size);
    std::vector<uint8_t> pixels;
    pixels.reserve(cover.values.size() * 4);
    for (const uint8_t value : cover.values)
        pixels.insert(pixels.end(), 4, value);
    line.width = cover.width;
    line.height = cover.height;
    if (cover.width && cover.height)
        line.texture = MakeTexture(target, cover.width, cover.height, pixels.data());
    return line;
}

void SdlCanvas::Text(std::string_view utf8, float size, const Box& box, TextPlace place, const Colour& colour)
{
    const float pixels = size * scale;
    const Point first = Pixel({box.left, box.top});
    const Point last = Pixel({box.right, box.bottom});
    const float height = platform::letters::LineHeight(Face::Regular, pixels);
    const bool isParagraph = place == TextPlace::Paragraph;
    const std::vector<std::string> shown =
        isParagraph ? platform::letters::Break(utf8, Face::Regular, pixels, last.x - first.x)
                    : std::vector<std::string>{std::string(utf8)};
    float top = isParagraph ? first.y : (first.y + last.y - height) / 2.0f;
    for (const std::string& each : shown)
    {
        const Line& line = LineOf(each, pixels);
        if (line.texture)
        {
            const float left = place == TextPlace::Right ? last.x - static_cast<float>(line.width) : first.x;
            const SDL_FRect area = {std::round(left), std::round(top), static_cast<float>(line.width),
                                    static_cast<float>(line.height)};
            SDL_SetTextureColorModFloat(line.texture, colour.red * colour.alpha, colour.green * colour.alpha,
                                        colour.blue * colour.alpha);
            SDL_SetTextureAlphaModFloat(line.texture, colour.alpha);
            SDL_RenderTexture(target, line.texture, nullptr, &area);
        }
        top += height;
    }
}

float SdlCanvas::TextWidth(std::string_view utf8, float size)
{
    return platform::letters::Width(utf8, Face::Regular, size * scale) / scale;
}

void SdlCanvas::Draw(Picture picture, Point middle, float degrees, bool isMirroredX, bool isMirroredY)
{
    SDL_Texture* const texture = pictures[static_cast<size_t>(picture)];
    float width = 0.0f;
    float height = 0.0f;
    SDL_GetTextureSize(texture, &width, &height);
    const Point place = Pixel(middle);
    const SDL_FRect area = {place.x - width * scale / 2.0f, place.y - height * scale / 2.0f, width * scale, height * scale};
    const int flip = (isMirroredX ? SDL_FLIP_HORIZONTAL : SDL_FLIP_NONE) | (isMirroredY ? SDL_FLIP_VERTICAL : SDL_FLIP_NONE);
    SDL_RenderTextureRotated(target, texture, nullptr, &area, degrees, nullptr, static_cast<SDL_FlipMode>(flip));
}
} // namespace install
