#include "install/shader_vertex.h"

#include <algorithm>
#include <array>
#include <bit>
#include <functional>
#include <optional>
#include <set>
#include <vector>

#include "install/shader_expression.h"

namespace install
{
namespace
{
using render::kNoModelNumber;
using render::ModelOutputKind;

using Vector3 = std::array<ExpressionId, 3>;
using Vector4 = std::array<ExpressionId, 4>;
using Matrix = std::array<Vector4, 3>; // rows

constexpr uint32_t kEye = 25;
constexpr uint32_t kPushAmounts = 26;
constexpr uint32_t kPushDirection = 27;
constexpr uint32_t kBrush = 33;
constexpr uint32_t kBrushDirection = 34;
constexpr uint32_t kBrushReach = 35;
constexpr uint32_t kWorldRows = 120;
constexpr uint32_t kBatch = 132;
constexpr uint32_t kFirstPlace = 133;
constexpr uint32_t kBoneStream = 10;
constexpr uint32_t kIndexStream = 11;
constexpr uint32_t kWind = 32;
constexpr uint32_t kCharacterWorld = 0;
constexpr uint32_t kCharacterScreen = 3;

class NoChoices : public BranchChooser
{
public:
    int Choose(Expressions&, ExpressionOp, ExpressionId) override { return -1; }
};

// Every step a vertex can go through is written out here as an expression, to see which of them the shader has.
class VertexDescriber
{
public:
    VertexDescriber(const ShaderCode& code_, render::ModelVertexData& out_) : code(code_), out(out_) {}

    std::string Run(render::ModelVertexShader* shader)
    {
        out = {};
        out.push = kNoModelNumber;
        zero = all.Number(0.0);
        one = all.Number(1.0);
        w = one;
        if (!Elements())
            return "a vertex of an unusual kind";
        const std::string problem = Shader(shader);
        out.normal = OffsetOf(directions, 0);
        out.tangent = OffsetOf(directions, 1);
        out.binormal = OffsetOf(directions, 2);
        for (uint32_t i = 0; i < render::kModelPlaces; ++i)
            out.places[i] = OffsetOf(places, i);
        for (uint32_t i = 0; i < render::kModelColours; ++i)
            out.colours[i] = OffsetOf(bytes, i);
        return problem;
    }

private:
    std::string Shader(render::ModelVertexShader* shader)
    {
        using enum render::ModelVertexShader;
        out.weights = bones.empty() ? kNoModelNumber : OffsetOf(bytes, 0);
        if (readsIndices)
        {
            *shader = Area;
            return "";
        }
        if (std::ranges::count(code.instructions, ShaderInstructionKind_TextureFetch, &ShaderInstruction::kind))
        {
            *shader = Grass;
            out.batched = 1;
            return "";
        }

        NoChoices choices;
        std::string problem;
        if (!RunVertexShader(code, choices, all, &result, &problem))
            return problem;
        for (const ExpressionId component : result.position)
            Constants(component, &constants);
        if (constants.contains(kWind))
        {
            *shader = Flag;
            return "";
        }
        *shader = Common;
        Batch();
        do
        {
            // Normals, tangents and binormals have the same format, so which is which is found by trying.
            if (Position())
                problem = Outputs(&VertexDescriber::Output);
            else if (problem.empty())
                problem = "a position: " + all.Text(result.position[0], 6);
            if (problem.empty())
                return "";
        } while (std::ranges::next_permutation(directions).found);

        *shader = Character;
        w = In(0, 3);
        out.weights = OffsetOf(bytes, 0);
        do
        {
            if (!bones.empty() && CharacterPosition())
                problem = Outputs(&VertexDescriber::CharacterOutput);
            if (problem.empty())
                return "";
        } while (std::ranges::next_permutation(directions).found);
        return problem;
    }

    // ---- The vertex as it is in memory, where the format says what most of it is.

    bool Elements()
    {
        uint32_t stream = 0;
        for (const ShaderInstruction& instruction : code.instructions)
        {
            if (instruction.kind != ShaderInstructionKind_VertexFetch)
                continue;
            const ShaderVertexFetch& fetch = instruction.vertex;
            stream = fetch.mini ? stream : fetch.stream;
            readsIndices |= stream == kIndexStream;
            if (stream >= kBoneStream)
                continue;
            const auto offset = static_cast<uint32_t>(fetch.offset);
            if (stream == 0 && fetch.stride)
                out.stride = fetch.stride;
            if (offset == 0)
            {
                const bool floats = fetch.format == ShaderFormat_32_32_32_Float;
                if (!floats && fetch.format != ShaderFormat_16_16_16_16_Float)
                    return false;
                out.wholeFloats = floats;
                out.shapes = std::max(out.shapes, stream);
                continue;
            }
            if (stream != 0)
                return false;
            std::vector<uint32_t>* list = nullptr;
            if (fetch.format == ShaderFormat_16_16_16_16 && fetch.integer)
                list = &bones;
            else if (fetch.format == ShaderFormat_8_8_8_8)
                list = &bytes;
            else if (fetch.format == ShaderFormat_2_10_10_10)
                list = &directions;
            else if (fetch.format == ShaderFormat_16_16_Float)
                list = &places;
            else
                return false;
            if (std::ranges::find(*list, offset) == list->end())
                list->push_back(offset);
        }
        for (auto* const list : {&bones, &bytes, &directions, &places})
            std::ranges::sort(*list);
        out.bones = OffsetOf(bones, 0);
        return code.bound && directions.size() <= 3 && bones.size() <= 1 && places.size() <= render::kModelPlaces &&
               bytes.size() <= render::kModelColours;
    }

    static uint32_t OffsetOf(const std::vector<uint32_t>& list, uint32_t index)
    {
        return index < list.size() ? list[index] : kNoModelNumber;
    }

    ExpressionId In(uint32_t offset, uint32_t component, uint32_t stream = 0)
    {
        return all.Make(ExpressionOp::Fetched, {vertex}, (stream * 4096 + offset) * 4 + component);
    }

    Vector3 In3(uint32_t offset, uint32_t stream = 0) { return {In(offset, 0, stream), In(offset, 1, stream), In(offset, 2, stream)}; }

    // ---- Arithmetic.

    ExpressionId C(uint32_t number, uint32_t component) { return all.Leaf(ExpressionOp::Constant, number * 4 + component); }

    ExpressionId Minus(ExpressionId a, ExpressionId b) { return all.Sum(a, all.Times(-1.0, b)); }

    ExpressionId Dot(const Vector3& a, const Vector3& b)
    {
        const ExpressionId products[] = {all.Product(a[0], b[0]), all.Product(a[1], b[1]), all.Product(a[2], b[2])};
        return all.Sum(products);
    }

    // With a row of a matrix, the fourth of which is where it moves to.
    ExpressionId Move(const Vector3& a, const Vector4& row) { return all.Sum(Turn(a, row), all.Product(row[3], w)); }
    ExpressionId Turn(const Vector3& a, const Vector4& row) { return Dot(a, {row[0], row[1], row[2]}); }

    Vector4 Row(uint32_t number) { return {C(number, 0), C(number, 1), C(number, 2), C(number, 3)}; }

    Vector3 Scale(const Vector3& a, ExpressionId b) { return {all.Product(a[0], b), all.Product(a[1], b), all.Product(a[2], b)}; }
    Vector3 Plus(const Vector3& a, const Vector3& b) { return {all.Sum(a[0], b[0]), all.Sum(a[1], b[1]), all.Sum(a[2], b[2])}; }
    Vector3 Normalized(const Vector3& a) { return Scale(a, all.Make(ExpressionOp::ReciprocalRoot, {Dot(a, a)})); }

    void Constants(ExpressionId id, std::set<uint32_t>* numbers)
    {
        if (!seen.insert(id).second)
            return;
        const Expression e = all[id];
        if (e.op == ExpressionOp::Constant)
            numbers->insert(e.data >> 2);
        for (const ExpressionId part : e.parts)
            Constants(part, numbers);
    }

    // ---- A batch: a vertex's number / the batch's size is the one to read, and the rest which copy it is of.

    void Batch()
    {
        vertex = all.Leaf(ExpressionOp::Input, kVertexNumberInput * 4);
        if (!constants.contains(kBatch))
            return;
        const ExpressionId number = all.Make(ExpressionOp::Floor, {all.Product(vertex, C(kBatch, 0))});
        const ExpressionId copy = all.Sum(all.Product(number, C(kBatch, 1)), vertex);
        place = all.Make(ExpressionOp::Floor, {all.Sum(all.Product(copy, C(kBatch, 3)), all.Number(0.5))});
        vertex = number;
        out.batched = 1;
    }

    // ---- The matrices that move it.

    Matrix Bones()
    {
        Matrix matrix;
        for (uint32_t row = 0; row < 3; ++row)
            for (uint32_t i = 0; i < 4; ++i)
            {
                ExpressionId sum = zero;
                for (uint32_t bone = 0; bone < 4; ++bone)
                {
                    const uint32_t place10 = (kBoneStream * 4096 + row * 16) * 4 + i;
                    const ExpressionId weight = In(out.weights, bone);
                    const ExpressionId part =
                        all.Product(all.Make(ExpressionOp::Fetched, {In(out.bones, bone)}, place10), weight);
                    sum = bone ? all.Make(ExpressionOp::Choose,
                                          {all.Make(ExpressionOp::IsNotEqual, {weight, zero}), all.Sum(part, sum), sum})
                               : part;
                }
                matrix[row][i] = sum;
            }
        return matrix;
    }

    Matrix Place()
    {
        Matrix matrix;
        for (uint32_t row = 0; row < 3; ++row)
            for (uint32_t i = 0; i < 4; ++i)
                matrix[row][i] = all.Make(ExpressionOp::Relative, {place}, (kFirstPlace + row) * 4 + i);
        return matrix;
    }

    static Vector3 Each(const Matrix& matrix, const std::function<ExpressionId(const Vector4&)>& of)
    {
        return {of(matrix[0]), of(matrix[1]), of(matrix[2])};
    }

    // ---- The position: where the shader's own last step starts from, and the steps that make the same of the vertex.

    bool Position()
    {
        const Expression last = all[result.position[2]];
        const double offset = last.op == ExpressionOp::Sum ? last.number : 0.0;
        out.depthOffset = static_cast<float>(offset);
        const ExpressionId depth = Minus(result.position[2], all.Number(offset));
        for (const uint32_t shapeWeights : out.shapes ? constants : std::set<uint32_t>{0})
            for (size_t i = 0; i < (bones.empty() ? 1 : bytes.size()); ++i)
            {
                out.shapeWeights = shapeWeights;
                out.weights = bones.empty() ? kNoModelNumber : bytes[i];
                if (Reaches(depth))
                    return true;
            }
        return false;
    }

    bool Reaches(ExpressionId depth)
    {
        const Vector3 start = Moved();
        FindFrame();
        out.push = kNoModelNumber;
        out.pushUnturned = 0;
        out.lean = out.duck = 0.0f;
        if (Clips(start, depth))
            return true;
        if (constants.contains(kPushDirection) && !directions.empty())
            for (const uint32_t push : constants)
                for (const bool turned : {true, false})
                {
                    out.push = push;
                    out.pushUnturned = !turned;
                    if (Clips(Pushed(start, push, turned ? frame[2] : ownNormal), depth))
                        return true;
                }
        out.push = kNoModelNumber;
        if (constants.contains(kBrush))
            for (const float lean : Literals())
                for (const float duck : Literals())
                {
                    out.lean = lean;
                    out.duck = duck;
                    if (Clips(Swayed(start, lean, duck), depth))
                        return true;
                }
        return false;
    }

    std::set<float> Literals() const
    {
        std::set<float> values;
        for (const ShaderLiteral& literal : code.literals)
            for (const uint32_t bits : literal.bits)
                values.insert(std::bit_cast<float>(bits));
        return values;
    }

    bool Clips(const Vector3& at, ExpressionId depth)
    {
        for (const uint32_t row : constants)
            if (result.position[0] == Move(at, Row(row)) && result.position[1] == Move(at, Row(row + 1)) &&
                depth == Move(at, Row(row + 2)) && result.position[3] == Move(at, Row(row + 3)))
            {
                out.clipRow = row;
                for (uint32_t i = 0; i < 3; ++i)
                    world[i] = Move(at, Row(kWorldRows + i));
                return true;
            }
        return false;
    }

    Vector3 Moved()
    {
        Vector3 at = In3(0);
        for (uint32_t i = 0; i < out.shapes; ++i)
            at = Plus(at, Scale(In3(0, i + 1), C(out.shapeWeights + i / 4, i % 4)));
        if (out.batched)
            at = Each(Place(), [&](const Vector4& row) { return Move(at, row); });
        return bones.empty() ? at : Each(Bones(), [&](const Vector4& row) { return Move(at, row); });
    }

    // The directions of the texture's space, turned with the vertex.
    void FindFrame()
    {
        const auto count = directions.size();
        const Vector3 none = {zero, zero, zero};
        frame = {count > 2 ? In3(directions[2]) : none, count > 1 ? In3(directions[1]) : none,
                 count ? In3(directions[0]) : none};
        ownNormal = frame[2];
        if (out.batched)
            for (Vector3& axis : frame)
                axis = Each(Place(), [from = axis, this](const Vector4& row) { return Turn(from, row); });
        const Vector3& t = frame[1];
        const Vector3& n = frame[2];
        if (count == 2)
        {
            for (uint32_t i = 0; i < 3; ++i)
            {
                const uint32_t j = (i + 1) % 3;
                const uint32_t k = (i + 2) % 3;
                frame[0][i] = Minus(all.Product(t[j], n[k]), all.Product(t[k], n[j]));
            }
            frame[0] = Scale(Normalized(frame[0]), In(directions[1], 3));
        }
        if (!bones.empty())
            for (Vector3& axis : frame)
                axis = Normalized(Each(Bones(), [from = axis, this](const Vector4& row) { return Turn(from, row); }));
    }

    Vector3 Pushed(const Vector3& at, uint32_t push, const Vector3& n)
    {
        const Vector3 c = {C(kPushDirection, 0), C(kPushDirection, 1), C(kPushDirection, 2)};
        const Vector3 towards = Normalized(Plus(Scale(c, C(kPushDirection, 3)), n));
        const ExpressionId much = all.Sum(all.Product(Dot(towards, n), C(kPushAmounts, 2)), C(kPushAmounts, 1));
        const Vector3 way = Plus(Scale(Plus(towards, Scale(n, all.Number(-1.0))), much), n);
        return Plus(at, Scale(Scale(way, C(push, 0)), C(kPushAmounts, 0)));
    }

    Vector3 Swayed(const Vector3& at, float lean, float duck)
    {
        const ExpressionId height = In(0, 1);
        const Vector3 offset = {Minus(at[0], C(kBrush, 0)), all.Times(0.2f, Minus(at[1], C(kBrush, 1))),
                                Minus(at[2], C(kBrush, 2))};
        const ExpressionId distance =
            all.Make(ExpressionOp::Reciprocal, {all.Make(ExpressionOp::ReciprocalRoot, {Dot(offset, offset)})});
        const ExpressionId near = all.Product(Minus(C(kBrushReach, 0), distance), height);
        const ExpressionId below = all.Product(Minus(C(kBrushReach, 1), distance), height);
        const ExpressionId side = all.Make(
            ExpressionOp::Saturate, {all.Product(all.Times(lean, all.Product(near, height)), C(kBrush, 3))});
        const ExpressionId down = all.Make(ExpressionOp::Maximum, {all.Times(duck, below), zero});
        Vector3 swayed =
            Plus(at, Scale({C(kBrushDirection, 0), C(kBrushDirection, 1), C(kBrushDirection, 2)}, side));
        swayed[1] = Minus(swayed[1], all.Product(down, C(kBrushReach, 2)));
        return swayed;
    }

    // ---- What it hands on.

    std::string Outputs(bool (VertexDescriber::*find)(const ExpressionId (&value)[4], render::ModelOutputData* to))
    {
        for (uint32_t i = 0; i < std::size(kShaderInputs); ++i)
        {
            const ExpressionId(&value)[4] = result.outputs[i];
            if (result.written[i] && (i >= render::kModelOutputs || !(this->*find)(value, &out.outputs[i])))
                return "an output: " + all.Text(value[0], 6) + ", " + all.Text(value[1], 6) + ", " + all.Text(value[2], 6) +
                       ", " + all.Text(value[3], 6);
        }
        return "";
    }

    bool Output(const ExpressionId (&value)[4], render::ModelOutputData* to)
    {
        *to = {};
        const auto is = [&](const Vector3& a, ExpressionId w)
        { return value[0] == a[0] && value[1] == a[1] && value[2] == a[2] && value[3] == w; };
        if (is(world, one))
        {
            to->kind = ModelOutputKind::World;
        }
        else if (!directions.empty() && is(InWorld(frame[2]), zero))
        {
            to->kind = ModelOutputKind::Normal;
        }
        else if (const uint32_t axis = FrameAxis(value); axis < 3)
        {
            to->kind = ModelOutputKind::Frame;
            to->index = axis;
        }
        else if (directions.size() > 1 && is(EyeInFrame(), zero))
        {
            to->kind = ModelOutputKind::EyeInFrame;
        }
        else if (const uint32_t colour = Colour(value); colour < bytes.size())
        {
            to->kind = ModelOutputKind::Colour;
            to->index = colour;
        }
        else
        {
            const auto first = Places(value[0], value[1]);
            const auto second = Places(value[3], value[2]);
            if (!first || !second)
                return false;
            to->kind = ModelOutputKind::Places;
            to->places[0] = *first;
            to->places[1] = *second;
        }
        return true;
    }

    uint32_t Colour(const ExpressionId (&value)[4])
    {
        const auto same = [&](uint32_t offset)
        {
            return value[0] == In(offset, 0) && value[1] == In(offset, 1) && value[2] == In(offset, 2) &&
                   value[3] == In(offset, 3);
        };
        return static_cast<uint32_t>(std::ranges::find_if(bytes, same) - bytes.begin());
    }

    Vector3 InWorld(const Vector3& direction)
    {
        return {Turn(direction, Row(kWorldRows)), Turn(direction, Row(kWorldRows + 1)), Turn(direction, Row(kWorldRows + 2))};
    }

    uint32_t FrameAxis(const ExpressionId (&value)[4])
    {
        uint32_t axis = directions.size() > 1 && value[3] == zero ? 0 : 3;
        for (; axis < 3; ++axis)
            if (value[0] == Turn(frame[0], Row(kWorldRows + axis)) && value[1] == Turn(frame[1], Row(kWorldRows + axis)) &&
                value[2] == Turn(frame[2], Row(kWorldRows + axis)))
                break;
        return axis;
    }

    Vector3 EyeInFrame()
    {
        const Vector3 toEye = {Minus(C(kEye, 0), world[0]), Minus(C(kEye, 1), world[1]), Minus(C(kEye, 2), world[2])};
        return {Dot(toEye, InWorld(frame[0])), Dot(toEye, InWorld(frame[1])), Dot(toEye, InWorld(frame[2]))};
    }

    std::optional<uint32_t> Places(ExpressionId u, ExpressionId v)
    {
        if (u == zero && v == zero)
            return kNoModelNumber | kNoModelNumber << 8;
        std::set<uint32_t> rows;
        seen.clear();
        Constants(u, &rows);
        for (uint32_t set = 0; set < places.size(); ++set)
        {
            const Vector3 at = {In(places[set], 0), In(places[set], 1), zero};
            if (u == at[0] && v == at[1])
                return set | kNoModelNumber << 8;
            for (const uint32_t row : rows)
                if (u == Move(at, Row(row)) && v == Move(at, Row(row + 1)))
                    return set | row << 8;
        }
        return std::nullopt;
    }

    // ---- The characters' shaders that have the world's matrix on its own, and don't leave out the position's w.

    Vector3 RowsOf(const Vector3& at, uint32_t first) { return {Move(at, Row(first)), Move(at, Row(first + 1)), Move(at, Row(first + 2))}; }

    bool CharacterPosition()
    {
        const Vector3 skinned = Each(Bones(), [&](const Vector4& row) { return Move(In3(0), row); });
        world = RowsOf(skinned, kCharacterWorld);
        shadowed = RowsOf(skinned, kWorldRows);
        const Vector3 screen = RowsOf(world, kCharacterScreen);
        for (size_t i = 0; i < directions.size(); ++i)
        {
            const Vector3 own = In3(directions[i]);
            frame[i] = Each(Bones(), [&](const Vector4& row) { return Turn(own, row); });
            if (i == 0)
                frame[i] = {Turn(frame[i], Row(kCharacterWorld)), Turn(frame[i], Row(kCharacterWorld + 1)),
                            Turn(frame[i], Row(kCharacterWorld + 2))};
            const ExpressionId length = all.Make(ExpressionOp::Absolute, {Dot(frame[i], frame[i])});
            frame[i] = Scale(frame[i], all.Make(ExpressionOp::ReciprocalRoot, {length}));
        }
        return result.position[0] == screen[0] && result.position[1] == screen[1] && result.position[2] == screen[2] &&
               result.position[3] == Move(world, Row(kCharacterScreen + 3));
    }

    bool CharacterOutput(const ExpressionId (&value)[4], render::ModelOutputData* to)
    {
        *to = {};
        const auto is = [&](const Vector3& a, ExpressionId last)
        { return value[0] == a[0] && value[1] == a[1] && value[2] == a[2] && value[3] == last; };
        if (is(world, zero))
        {
            to->kind = ModelOutputKind::World;
            return true;
        }
        for (uint32_t i = 0; i < directions.size(); ++i)
            if (is(frame[i], zero))
            {
                to->kind = ModelOutputKind::Direction;
                to->index = i;
                return true;
            }
        std::set<uint32_t> rows;
        seen.clear();
        for (const ExpressionId component : value)
            Constants(component, &rows);
        for (uint32_t set = 0; set < places.size(); ++set)
        {
            const Vector3 at = {In(places[set], 0), In(places[set], 1), zero};
            to->places[0] = set | kNoModelNumber << 8;
            to->places[1] = kNoModelNumber | kNoModelNumber << 8;
            to->kind = ModelOutputKind::Places;
            if (is(at, zero))
                return true;
            to->kind = ModelOutputKind::Projected;
            for (const uint32_t row : rows)
            {
                to->places[0] = set | row << 8;
                if (is({all.Sum(Turn(at, Row(row)), Row(row)[3]), all.Sum(Turn(at, Row(row + 1)), Row(row + 1)[3]),
                        all.Sum(Turn(at, Row(row + 2)), Row(row + 2)[3])},
                       zero))
                    return true;
            }
        }
        *to = {ModelOutputKind::Shadowed};
        for (const uint32_t row : rows)
        {
            const Vector3 seenAt = RowsOf(shadowed, row);
            const ExpressionId depth = Move(shadowed, Row(row + 3));
            to->index = row;
            if (is({all.Times(0.5, all.Sum(seenAt[0], depth)), all.Times(0.5, Minus(depth, seenAt[1])), seenAt[2]}, depth))
                return true;
        }
        return false;
    }

    const ShaderCode& code;
    render::ModelVertexData& out;
    Expressions all;
    VertexResult result;
    std::set<ExpressionId> seen;
    std::set<uint32_t> constants; // the position's

    // Offsets in stream 0.
    std::vector<uint32_t> bones;
    std::vector<uint32_t> bytes;      // weights and colours
    std::vector<uint32_t> directions; // the normal, the tangent and the binormal
    std::vector<uint32_t> places;

    ExpressionId zero = 0;
    ExpressionId one = 0;
    ExpressionId w = 0; // the position's
    bool readsIndices = false;
    Vector3 shadowed = {};             // where the vertex is for the cascades of the shadows
    ExpressionId vertex = 0;           // the number of the one to read
    ExpressionId place = 0;            // which copy of a batch
    Vector3 world = {};                // where the vertex is in the end
    std::array<Vector3, 3> frame = {}; // its binormal, tangent and normal
    Vector3 ownNormal = {};            // as it is in memory
};
} // namespace

bool DescribeModelVertex(const ShaderCode& code, render::ModelVertexShader* shader, render::ModelVertexData* out,
                         std::string* why)
{
    *why = VertexDescriber(code, *out).Run(shader);
    return why->empty();
}
} // namespace install
