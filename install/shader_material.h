#pragma once

#include <array>
#include <cstdint>
#include <string>
#include <vector>

#include "install/shader_code.h"
#include "render/material.h"

// A model's pixel shader as a description of its material, for src/render/shaders/model.hlsl to draw it from.
namespace install
{
using render::MaterialDirection;
using render::MaterialLeftover;
using render::MaterialLight;
using render::MaterialOperation;
using render::MaterialReadKind;
using render::MaterialSource;
using render::MaterialTint;

// The same as render::MaterialValueData and the others, with only what each has.
struct MaterialValue
{
    static constexpr uint8_t kFirstLiteral = 0x80; // the material's own literals come after the constants

    double number = 0.0;
    double scale = 0.0;
    uint8_t registers[2] = {render::kNoMaterialIndex, render::kNoMaterialIndex};
    uint8_t swizzles[2] = {0, 0}; // which component each channel takes, two bits each

    bool operator==(const MaterialValue&) const = default;
};

struct MaterialTerm
{
    MaterialSource source = MaterialSource::None;
    uint8_t read = 0;
    uint8_t swizzle = 0;
    bool saturated = false;
    MaterialValue scale;
    MaterialValue offset;

    bool operator==(const MaterialTerm&) const = default;
};

struct MaterialLayer
{
    MaterialOperation operation = MaterialOperation::Set;
    bool masked = false;
    MaterialTerm term;
    MaterialTerm mask;

    bool operator==(const MaterialLayer&) const = default;
};

using MaterialLayers = std::vector<MaterialLayer>;

struct MaterialPart
{
    MaterialLight light = MaterialLight::None;
    MaterialTint tint = MaterialTint::Nothing;
    MaterialLayers layers;
};

// A texture read, once for all its uses.
struct MaterialRead
{
    uint8_t constant = 0; // the fetch constant
    MaterialReadKind kind = MaterialReadKind::Plain;
    uint8_t input = 0; // the interpolator with the coordinates and which two of its components they are
    uint8_t components = 0;
    MaterialTerm height;  // a parallax's
    MaterialValue scale;  // the parallax's
    MaterialValue offset; // the parallax's, or a volume's third coordinate
    bool saturated = false;
    bool flat = false; // without the directions' z
    double facingScale = 1.0;
    MaterialDirection directions[2] = {MaterialDirection::Normal, MaterialDirection::ToEye};
    uint8_t directionInputs[2] = {0, 0};
    MaterialLeftover leftover = MaterialLeftover::None; // the second direction's
    MaterialLayers axis;                                // the direction that is layers
    uint8_t axisDepth = 0;                              // 1 + the interpolator that its z is from instead
    uint8_t paint = 0; // 1 + the paint's read, when that is the second direction while something is painted

    bool operator==(const MaterialRead&) const = default;
};

// Paint and the slot's colour are always in the layers: without them, the paint's amounts are 0, 1, 0, 1 and the colour 1.
struct Material
{
    static constexpr uint8_t kNoInput = render::kNoMaterialIndex;

    bool lit = false;
    bool shadowed = false;
    uint8_t biases = 0; // of the shadow: 1 is each cascade's own, 2 is also the one they share
    bool painted = false;
    bool exposed = false; // what the frame's switches can do to it
    bool greys = false;
    bool overlaid = false;
    bool nearLit = false;
    MaterialValue gloss;
    MaterialTerm roughness; // to the power, a factor of the gloss when that isn't 0
    double roughnessPower = 0.0;
    std::vector<std::array<double, 3>> literals;
    std::vector<MaterialRead> reads;
    std::vector<MaterialPart> parts;
    bool gleams = false; // the sun's highlight adds to the opacity
    MaterialLayers drop; // when there are any, pixels where it isn't negative are dropped

    uint8_t position = kNoInput; // interpolators
    uint8_t normal = kNoInput;   // the vertices'
    uint8_t rows[3] = {kNoInput, kNoInput, kNoInput}; // of the matrix from the texture's space, when there are bumps
    uint8_t view = kNoInput;                          // the eye's direction in the texture's space
    MaterialLayers bumps;                             // x and y of the normal in the texture's space
    MaterialLayers slopes;                            // added to those, but not to what z comes from
    int8_t recolourMask = -1;                         // the read with it, when there is one
};

// False with the reason for one that isn't a material of the usual form.
bool DescribeMaterial(const ShaderCode& code, Material* material, std::string* why);

// As the shader reads it. False for one with more of something than that has room for.
bool PackMaterial(const Material& material, render::MaterialData* out);
} // namespace install
