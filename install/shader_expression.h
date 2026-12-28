#pragma once

#include <cstdint>
#include <deque>
#include <iterator>
#include <map>
#include <span>
#include <string>
#include <utility>
#include <vector>

#include "install/shader_code.h"

// What a shader works out, as expressions: the microcode is run once with a symbol for every constant,
// interpolator and texture instead of a number. Equal expressions have the same number, so they compare at once.
namespace install
{
using ExpressionId = uint32_t;

enum class ExpressionOp : uint8_t
{
    Number,      // number
    Constant,    // data is the register * 4 + the component
    Input,       // data is the interpolator * 4 + the component, in the order of kShaderInputs
    Texture,     // data is the fetch constant * 16 + the dimension * 4 + the component; the coordinates are its parts
    Name,        // data is what NameParts was told, * 4 + the component
    Sum,         // number + every part times its factor
    Product,     // number * the parts
    Saturate,
    Absolute,
    SquareRoot,
    ReciprocalRoot,
    Reciprocal,
    Exponential, // 2 to the power
    Logarithm,
    Fraction,
    Floor,
    Truncate,
    Maximum,
    Minimum,
    IsEqual, // 1 or 0
    IsNotEqual,
    IsGreater,
    IsGreaterOrEqual,
    Choose, // the second part when the first isn't 0, or else the third
    Cube,   // data is the component of what the microcode's cube operation makes of three parts
    Other,  // sines, a texture's level of detail and other rare things; data says which
    Fetched,  // data is (the stream * 4096 + the offset) * 4 + the component; the vertex's number is its part
    Relative, // a constant counted from the address, which is its part; data as for Constant
};

struct Expression
{
    ExpressionOp op = ExpressionOp::Number;
    double number = 0.0;
    uint32_t data = 0;
    std::vector<ExpressionId> parts;
    std::vector<double> factors; // a sum's
};

// D3DDECLUSAGE and index of the interpolators, in the order that every shader has them.
struct ShaderInput
{
    uint32_t usage;
    uint32_t index;
};
constexpr ShaderInput kShaderInputs[] = {{5, 0}, {5, 1},  {5, 2},  {5, 3}, {5, 4}, {5, 5}, {5, 6}, {5, 7}, {5, 8},
                                         {5, 9}, {10, 0}, {10, 1}, {3, 0}, {3, 1}, {3, 2}, {6, 0}, {7, 0}};
constexpr uint32_t kColourInput = 10;
constexpr uint32_t kPixelInput = 17; // the pixel's place on the target
constexpr uint32_t kPointInput = 18;

class Expressions
{
public:
    const Expression& operator[](ExpressionId id) const { return m_all[id]; }

    ExpressionId Number(double value);
    ExpressionId Leaf(ExpressionOp op, uint32_t data);
    ExpressionId Make(ExpressionOp op, std::vector<ExpressionId> parts, uint32_t data = 0);
    ExpressionId Sum(std::span<const ExpressionId> parts);
    ExpressionId Product(std::span<const ExpressionId> parts);
    ExpressionId Sum(ExpressionId a, ExpressionId b);
    ExpressionId Product(ExpressionId a, ExpressionId b);
    ExpressionId Times(double factor, ExpressionId a);

    bool IsNumber(ExpressionId id, double value) const;
    // The terms of a sum, the number among them, or the expression itself.
    std::vector<ExpressionId> Terms(ExpressionId id);
    // The factors of a product without its number, which goes to *number.
    std::vector<ExpressionId> Factors(ExpressionId id, double* number) const;

    // From now on, whatever turns out to be one of these is the name instead.
    void NameParts(const std::map<ExpressionId, uint32_t>& names) { m_names = names; }

    std::string Text(ExpressionId id, int depth = 12) const;

private:
    ExpressionId Intern(Expression expression);
    ExpressionId Scaled(double factor, ExpressionId rest);
    // What it is where a test is known to be true (side 1) or false (side 2).
    ExpressionId Under(ExpressionId id, ExpressionId test, size_t side, int depth = 3);

    std::deque<Expression> m_all; // which never moves those that it has when more are added, as they're referred to
    std::map<std::string, ExpressionId> m_known;
    std::map<ExpressionId, uint32_t> m_names;
};

// Decides a branch on something that isn't a number: 1 or 0 for the way to go, or -1 for both.
class BranchChooser
{
public:
    virtual ~BranchChooser() = default;
    virtual int Choose(Expressions& all, ExpressionOp test, ExpressionId value) = 0;
};

struct PixelResult
{
    ExpressionId colour[4] = {};
    bool kills = false;
    ExpressionId killed = 0; // not 0 where the pixel is dropped
    uint32_t boolsRead[8] = {};
};

// A vertex shader's only input, everything else is Fetched.
constexpr uint32_t kVertexNumberInput = 19;

struct VertexResult
{
    ExpressionId position[4] = {};
    ExpressionId outputs[std::size(kShaderInputs)][4] = {};
    uint8_t written[std::size(kShaderInputs)] = {}; // a bit for each component
};

// Runs a pixel shader; bools has the shader's bool constants, 128 of them. False with the reason when it has something
// that no pixel shader of the models does.
bool RunPixelShader(const ShaderCode& code, const uint32_t (&bools)[4], BranchChooser& chooser, Expressions& all,
                    PixelResult* result, std::string* why);
bool RunVertexShader(const ShaderCode& code, BranchChooser& chooser, Expressions& all, VertexResult* result, std::string* why);
} // namespace install
