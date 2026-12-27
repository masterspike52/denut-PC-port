#pragma once

#include <cstddef>
#include <cstdint>

// What src/render/shaders/model.hlsl draws a model's surface from. install/shader_material.cpp makes one from each pixel
// shader of the models, and each draw works out its values from the shader's constants.
namespace render
{
constexpr uint32_t kMaterialBuffer = 2;
constexpr uint32_t kMaterialParts = 8;
constexpr uint32_t kMaterialLiterals = 2;
constexpr uint32_t kMaterialReads = 10;
constexpr uint32_t kMaterialLayers = 24;
constexpr uint8_t kNoMaterialIndex = 0xFF;

// number + scale * first * second, each three components of a pixel shader constant.
struct MaterialValueData
{
    float number;
    float scale;           // 0 without the registers
    uint8_t registers[2];  // from 0x80 on a literal of the material, or kNoMaterialIndex
    uint8_t swizzles[2];   // two bits for each of the three
};

enum class MaterialSource : uint8_t
{
    None, // only the offset
    Texture,
    VertexColour,
    ToEye,
    Normal,
    Recolour, // the slot's colour where its mask is, 1 elsewhere
};

// source * scale + offset
struct MaterialTermData
{
    MaterialSource source;
    uint8_t read; // the texture read
    uint8_t swizzle;
    uint8_t saturated;
    MaterialValueData scale;
    MaterialValueData offset;
};

enum class MaterialOperation : uint8_t
{
    Set,
    Multiply, // by the term, or with a mask by what lies between 1 and it
    Blend,    // towards the term by the mask
    Add,      // the term times the mask
};

struct MaterialLayerData
{
    MaterialTermData term;
    MaterialTermData mask;
    MaterialOperation operation;
    uint8_t masked;
    uint8_t unused[6];
};

struct MaterialRun
{
    uint8_t first; // of the layers
    uint8_t count;
};

// What a part's layers are multiplied by.
enum class MaterialLight : uint8_t
{
    None,
    Diffuse,
    Highlight,
    Glow,     // none, and it adds its brightness to the opacity instead of itself to the colour
    Opacity,  // none, and it's the opacity
    Sunlight, // the sun's colour where it isn't in the shadow
};

// What the frame's tint does to a part.
enum class MaterialTint : uint8_t
{
    Nothing,
    Colours,
    Removes,
    Adds, // it isn't there without the tint
};

struct MaterialPartData
{
    MaterialLight light;
    MaterialTint tint;
    MaterialRun layers;
};

enum class MaterialReadKind : uint8_t
{
    Plain,
    Volume,   // with a constant as the third coordinate
    Parallax, // moved towards the eye by another read's height
    Mirror,   // the reflected view as a sphere map's coordinates
    Cube,
    Facing,  // the dot product of two directions as both coordinates
    Overlay, // the frame's static, only for its switch and the last of the reads
};

enum class MaterialDirection : uint8_t
{
    Normal,
    ToEye,
    LongNormal, // the bumped normal before it's normalized
    Bumps,      // the bumped normal in the texture's space
    Input,      // an interpolator as it is
    NormalizedInput,
    Layers,
};

// Some shaders worked the slot's colour out in registers that a direction was still in. Where the mask is, that direction
// is then what the colour left in them.
enum class MaterialLeftover : uint8_t
{
    None,
    Hues,   // each channel's hue - 2/3
    Shades, // 1 - the mask, 6 * (the brightest channel - the darkest), the darkest
};

// The n-th read has texture and sampler n; cube and volume textures have views of their own after those.
struct MaterialReadData
{
    uint8_t constant; // the fetch constant
    MaterialReadKind kind;
    uint8_t input;      // the interpolator with the coordinates
    uint8_t components; // and the two of its components that they are
    uint8_t saturated;  // the dot product
    uint8_t flat;       // without the directions' z
    MaterialLeftover leftover; // of the second direction
    uint8_t axisDepth;         // 1 + the interpolator with the z of a direction that is layers, or 0
    MaterialDirection directions[2];
    uint8_t directionInputs[2];
    MaterialRun axis; // the direction that is layers
    uint8_t values;   // the layer whose term is the height, and whose mask's scale and offset are the coordinates'
    uint8_t paint;    // 1 + the paint's read, when that is the second direction while something is painted, or 0
    float facingScale;
    uint8_t unused1[12];
};

struct MaterialData
{
    uint8_t lit;
    uint8_t shadowed;
    uint8_t biases; // of the shadow: 1 is each cascade's own, 2 is also the one they share
    uint8_t painted;
    uint8_t exposed; // what the frame's switches can do to it
    uint8_t greys;
    uint8_t overlaid;
    uint8_t nearLit;
    uint8_t gleams; // the sun's highlight adds to the opacity
    uint8_t unused3;
    uint8_t readCount;
    uint8_t partCount;
    uint8_t recolourMask; // the read with it, or kNoMaterialIndex
    uint8_t gloss;        // the layer whose mask's offset it is, and whose term is the roughness
    uint8_t layerCount;
    uint8_t literalCount;

    // Interpolators, or kNoMaterialIndex.
    uint8_t position;
    uint8_t normal; // the vertices'
    uint8_t view;   // the eye's direction in the texture's space
    uint8_t unused0;
    uint8_t rows[4]; // of the matrix from the texture's space, when there are bumps; the fourth isn't used
    float roughnessPower; // 0 without roughness
    uint32_t unused1;

    MaterialRun bumps;  // x and y of the normal in the texture's space
    MaterialRun slopes; // added to those, but not to what z comes from
    MaterialRun drop;   // pixels where it isn't negative aren't drawn
    uint8_t unused2[10];

    MaterialPartData parts[kMaterialParts];
    MaterialReadData reads[kMaterialReads];
    float literals[kMaterialLiterals][4];
    MaterialLayerData layers[kMaterialLayers];
};

// A layer with its values worked out.
struct MaterialLayerConstants
{
    float termScale[3];
    uint32_t term; // MaterialTermData's first four bytes
    float termOffset[3];
    uint32_t mask;
    float maskScale[3];
    uint32_t operation; // and in the second byte whether it's masked
    float maskOffset[3];
    uint32_t unused;
};

// The shader's constant buffer b2: MaterialData up to its literals, then the layers.
struct MaterialConstants
{
    uint8_t shared[400];
    MaterialLayerConstants layers[kMaterialLayers];
};

static_assert(sizeof(MaterialReadData) == 32 && offsetof(MaterialData, parts) == 48);
static_assert(offsetof(MaterialData, literals) == sizeof(MaterialConstants::shared));
static_assert(offsetof(MaterialConstants, layers) == sizeof(MaterialConstants::shared));

// Fills in the part of the buffer that the material uses, from the pixel shader's float constants, and gives its bytes.
uint32_t WorkOutMaterial(const MaterialData& material, const float (*constants)[4], MaterialConstants* out);

// Everything that model.hlsl branches on, without the values. The build compiles a version of the shader for each that
// the game's models have (tools/materials), in which all of this is constant.
struct MaterialStructure
{
    uint32_t header[20]; // MaterialData up to its reads
    uint32_t reads[kMaterialReads][5];
    uint32_t layers[kMaterialLayers][3]; // the term, the mask and the operation, as in MaterialLayerConstants

    bool operator==(const MaterialStructure&) const = default;
};
static_assert(offsetof(MaterialData, reads) == sizeof(MaterialStructure::header));

MaterialStructure StructureOf(const MaterialData& material);
uint64_t HashOf(const MaterialStructure& structure);

// What tools/materials writes and the exe has as a resource: this, the versions in the order that the game comes to their
// models, the bytecode.
constexpr uint32_t kMaterialShadersMagic = 0x3254414D; // "MAT2"
constexpr uint16_t kMaterialShadersResource = 999;     // before those of cmake/shaders.cmake
constexpr uint16_t kMaterialVulkanShadersResource = 998;

struct MaterialShadersHeader
{
    uint32_t magic;
    uint32_t count;
    uint32_t firstCount; // of those that the title and the menu draw
    uint32_t unused;
};

struct MaterialShader
{
    uint64_t structure;
    uint32_t offset; // from the header
    uint32_t size;
    uint32_t testedOffset; // with the alpha test
    uint32_t testedSize;
};
} // namespace render
