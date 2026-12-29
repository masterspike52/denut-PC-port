#pragma once

#include <cstdint>
#include <vector>

#include "render/backend.h"

namespace render
{
// A draw of one triangle over that part of a target, with every state off. It waits for its pipeline.
DrawCall MakePass(const Rect& area);

// Makes the data b0 of both the draw's stages.
void SetPassConstants(Backend& backend, const void* data, uint32_t size, DrawCall* draw);

// The textures that passes draw to and read, by numbers of whoever has them.
class PassImages
{
public:
    PassImages(Backend& backend, uint32_t count) : m_backend(backend), m_images(count) {}

    // What was in it is gone, as each pass starts by drawing all that's read. None when there's no room for it.
    TextureId Get(uint32_t image, Format format, uint32_t width, uint32_t height, uint32_t samples = 1);
    TextureId Last(uint32_t image) const { return m_images[image].texture; } // what the last Get of it gave, as it is
    void EndFrame(bool ages); // lets go of those that haven't been drawn to for a while

private:
    struct Image
    {
        TextureId texture = TextureId::None;
        uint32_t width = 0;
        uint32_t height = 0;
        Format format = 0;
        uint32_t samples = 0;
        uint64_t frame = 0;
    };

    Backend& m_backend;
    std::vector<Image> m_images;
    uint64_t m_frame = 0;
};
} // namespace render
