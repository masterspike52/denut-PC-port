#pragma once

#include <cstdint>
#include <memory>
#include <vector>

#include "render/backend.h"

namespace render
{
struct MaterialData;
struct MaterialConstants;

// What a pixel of shaders/shine.hlsli is written to.
constexpr Format kShineFormat = 24; // R10G10B10A2_UNORM

// While it's on, the draws of shiny surfaces into the scene are also noted down to be done again, with
// shaders/model_shine.hlsl, once all of the scene's depths are there. No submit can come between, as their uploads end then.
struct ShineNotes
{
    bool isOn = false;
    TextureId colour = TextureId::None; // of the scene, as is the depth
    TextureId depth = TextureId::None;
    TextureId shine = TextureId::None; // the target they'll have
    std::vector<std::unique_ptr<DrawPart>> parts;
};

// What's left of a material for shaders/model_shine.hlsl, which says what everything here is.
struct ShineMaterial
{
    uint8_t places[8];
    uint8_t highlightRead;
    uint8_t surroundingsRead;
    uint8_t bumpsRead;
    uint8_t moreRead;
    uint8_t maskRead;
    uint8_t normal;
    uint8_t isBumped;
    uint8_t usedReads;
    float highlightScale[4];
    float surroundingsScale[4];
    float bumpsScale[2][4];
    float moreScale[2][4];
    float maskScale[4];
    float highlightNumber;
    float surroundingsNumber;
    float maskNumber;
    float polish;
    float bumpsNumber[2];
    float moreNumber[2];
    float blends;
    float unused[3];
};
static_assert(sizeof(ShineMaterial) == 11 * 16);

// False when a surface of that material mirrors too little to be seen.
bool WorkOutShine(const MaterialData& material, const MaterialConstants& values, ShineMaterial* out);

// Whether it's a draw that others can't be seen through, into the scene.
bool IsOfScene(const ShineNotes& notes, const DrawCall& draw);

// The same again for only those pixels of it that can be seen in the end.
DrawCall AsShine(const ShineNotes& notes, const DrawCall& draw, ShaderId pixel);
} // namespace render
