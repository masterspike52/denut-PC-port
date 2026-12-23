#pragma once

#include <cstddef>
#include <cstdint>

// What src/render/shaders/model_vertex.hlsl moves a model's vertices by, and what it hands to the pixel shader.
// install/shader_vertex.cpp makes one from each vertex shader of the models.
namespace render
{
constexpr uint32_t kModelOutputs = 11; // TEXCOORD0 to 9, then COLOR0
constexpr uint32_t kModelPlaces = 8;
constexpr uint32_t kModelColours = 4;
constexpr uint32_t kNoModelNumber = 0xFF;

enum class ModelOutputKind : uint32_t
{
    None, // zeros
    Places,
    World,      // the vertex in the world, and 1
    Normal,     // in the world
    Frame,      // an axis of the world in the texture's space: the binormal's, the tangent's and the normal's share of it
    EyeInFrame, // the direction to the eye in the texture's space
    Colour,
    Direction, // the character shader's: 0 the normal in the world, or the tangent (1) or binormal (2) in the model
    Projected, // the character shader's: texture coordinates moved by three rows
    Shadowed,  // the character shader's: where it is in the cascade of the sun's shadows that index is the first row of
};

// By kModelVertexShaders.
enum class ModelVertexShader : uint32_t
{
    Common,
    Character,
    Flag,
    Grass,
    Area,
};
constexpr const char* kModelVertexShaders[] = {"model_vertex", "model_vertex_character", "model_vertex_flag",
                                               "model_vertex_grass", "model_vertex_area"};

struct ModelOutputData
{
    ModelOutputKind kind;
    uint32_t index; // a Frame's axis: 0 x, 1 y, 2 z; or which Colour
    // Texture coordinates for x and y, then for w and z: which of the vertex's, or kNoModelNumber for zeros, and
    // above its 8 bits the first of the two constants that move them, or kNoModelNumber.
    uint32_t places[2];
};

// The layout is the shader's: b2, rows of four. Offsets are in a vertex, kNoModelNumber when it doesn't have it.
struct ModelVertexData
{
    uint32_t batched; // several copies in one draw, each with a place of its own in the constants from 133 on
    uint32_t bones;   // up to four of them move the vertex; their matrices are stream 10
    uint32_t shapes;  // blend shapes from stream 1 on, each times a component of the constants from shapeWeights on
    uint32_t shapeWeights;

    uint32_t clipRow;      // the first constant of the matrix to the screen
    uint32_t push;         // the constant whose x is how much 26 and 27 push the vertex out, or kNoModelNumber
    uint32_t pushUnturned; // along the normal as the vertex has it, which the bones didn't turn
    float depthOffset;

    float lean; // how strongly it leans away from what brushes against it, by the constants 33 to 35
    float duck; // and how strongly it goes down
    uint32_t stride;
    uint32_t wholeFloats; // positions and shapes are three floats instead of four halves

    uint32_t weights;
    uint32_t normal;
    uint32_t tangent;
    uint32_t binormal; // or the cross product of the tangent and the normal

    uint32_t places[kModelPlaces];
    uint32_t colours[kModelColours];
    ModelOutputData outputs[kModelOutputs];
};
static_assert(sizeof(ModelVertexData) == 288);
} // namespace render
