#pragma once

#include <cstdint>
#include <memory>
#include <string_view>
#include <vector>

#include "render/backend.h"

namespace render
{
struct MaterialData;
struct MaterialConstants;

// What a pixel of shaders/shine.hlsli is written to.
constexpr Format kShineFormat = 24; // R10G10B10A2_UNORM
constexpr Format kShineTintFormat = 28; // R8G8B8A8_UNORM
constexpr Format kGlassDepthFormat = 41; // R32_FLOAT

// While it's on, the draws of shiny surfaces into the scene are also noted down to be done again, with
// shaders/model_shine.hlsl, once all of the scene's depths are there. No submit can come between, as their uploads end then.
struct ShineNotes
{
    bool isOn = false;
    bool isOfGlass = false; // only what covers a part of what's behind it, instead of what's solid
    TextureId colour = TextureId::None; // of the scene, as is the depth
    TextureId depth = TextureId::None;
    TextureId shine = TextureId::None; // the target they'll have
    TextureId tint = TextureId::None; // the second one, of what rays bring
    TextureId glassDepth = TextureId::None; // the third one, of kGlassDepthFormat: glass isn't in the scene's depths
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
    uint32_t picture;
    float opacity; // about how much glass covers of what's behind it
    float unused;
    float tint[4];
};
static_assert(sizeof(ShineMaterial) == 12 * 16);

// False when a surface of that material mirrors too little to be seen.
bool WorkOutShine(const MaterialData& material, const MaterialConstants& values, ShineMaterial* out);

// Takes the game's pictures of the surroundings out of what the material draws, for rays to bring those instead. False
// when it has none.
bool DropSurroundings(const MaterialData& material, MaterialConstants* values);

// WorkOutShine for shaders/model_glass.hlsl, which has no such material: by the program's name. False for all others.
bool WorkOutGlassShine(std::string_view program, ShineMaterial* out);

// Whether it's a draw into the scene of the kind that the notes are of.
bool IsOfScene(const ShineNotes& notes, const DrawCall& draw);

// The same again for only those pixels of it that can be seen in the end.
DrawCall AsShine(const ShineNotes& notes, const DrawCall& draw, ShaderId pixel);
} // namespace render
