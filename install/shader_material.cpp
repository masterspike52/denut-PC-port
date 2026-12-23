#include "install/shader_material.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <format>
#include <functional>
#include <iterator>
#include <map>
#include <optional>
#include <set>

#include "install/shader_expression.h"

namespace install
{
namespace
{
// The game's pixel constants that every material shares; those before them are the material's own.
constexpr uint32_t kSunColour = 32;
constexpr uint32_t kAmbient = 35; // red's, then green's and blue's two on
constexpr uint32_t kSlotColour = 42;
constexpr uint32_t kTint = 45;
constexpr uint32_t kShadowBiases = 46;
constexpr uint32_t kSunDirection = 51;
constexpr uint32_t kEye = 52;
constexpr uint32_t kViewRows = 53;
constexpr uint32_t kFirstShadowRow = 55;
constexpr uint32_t kLastShadowRow = 68;
constexpr uint32_t kPaintAmounts = 69;
constexpr uint32_t kClock = 74;
constexpr uint32_t kOverlayTexture = 9;
constexpr uint32_t kPaintTexture = 11;
constexpr double kOverlayRepeats = 5.0;
constexpr uint32_t kFillDirection = 82;
constexpr uint32_t kFirstSwitch = 128;
constexpr uint32_t kTintSwitch = 129;
constexpr uint32_t kExposureSwitch = 130;
constexpr uint32_t kGreySwitch = 131;
constexpr uint32_t kOverlaySwitch = 132;
constexpr uint32_t kFirstLightSwitch = 243;

constexpr uint32_t kNoExpression = 0xFFFFFFFF;
constexpr uint32_t kMostDepth = 8;
constexpr uint32_t kScalar = 3; // instead of a channel
constexpr uint32_t kNoChannel = 4;
constexpr uint8_t kOwnChannels = 0 | 1 << 2 | 2 << 4;

// What names stand for.
enum : uint32_t
{
    Name_Normal,
    Name_ToEye,
    Name_Visibility,
    Name_Sun,
    Name_Fill,
    Name_Gleam,
    Name_Recolour,
};

// Always goes the way with paint and with the slot's colour: without them, the shader gets amounts and a colour that change
// nothing.
class Switches : public BranchChooser
{
public:
    bool hasRecolour = false;
    bool recoloured = true;
    bool unpainted = false;
    bool painted = false;
    ExpressionId mask = kNoExpression; // of the slot's colour

    int Choose(Expressions& all, ExpressionOp test, ExpressionId value) override
    {
        const Expression& e = all[value];
        const bool paint = e.op == ExpressionOp::Constant && e.data == kPaintAmounts * 4;
        if (test != ExpressionOp::IsGreater || (!paint && (e.op != ExpressionOp::Texture || !hasRecolour)))
            return -1;
        painted |= paint;
        mask = paint ? mask : value;
        return paint ? !unpainted : recoloured;
    }
};

// source * scale + offset of one channel.
struct Affine
{
    ExpressionId scale = 0;
    ExpressionId source = kNoExpression;
    ExpressionId offset = 0;
    bool saturated = false;
};

struct Step
{
    MaterialOperation operation;
    Affine term;
    std::optional<Affine> mask;
};

using Steps = std::vector<Step>;

class Describer
{
public:
    Describer(const ShaderCode& code_, Material& material_) : code(code_), material(material_) {}

    std::string Run()
    {
        for (const ShaderInstruction& instruction : code.instructions)
            for (const ShaderOperand& operand : instruction.alu.operands)
                switches.hasRecolour |= instruction.kind == ShaderInstructionKind_Alu && operand.constant &&
                                        operand.number == kSlotColour;
        NameShared();
        const PixelResult tinted = Shade(true);
        const PixelResult plain = Shade(false);
        if (problem.empty())
            Normal();
        if (!problem.empty())
            return problem;
        if (plain.kills)
            Drop(plain.killed);
        Colour(plain, tinted);
        if (plain.colour[3] == tinted.colour[3])
            Opacity(plain.colour[3], MaterialTint::Nothing);
        else
        {
            Opacity(plain.colour[3], MaterialTint::Removes);
            const bool gleams = material.gleams;
            Opacity(tinted.colour[3], MaterialTint::Adds);
            if (material.gleams != gleams)
                Fail("a highlight that only the tint shows");
        }
        material.painted = switches.painted;
        if (switches.mask != kNoExpression)
            material.recolourMask = static_cast<int8_t>(all[Rewrite(switches.mask)].data >> 4);
        ReadSwitches(plain);
        if (material.overlaid)
            Overlay(Shade(false, true).colour[3]);
        return problem;
    }

private:
    void Fail(const std::string& what)
    {
        if (problem.empty())
            problem = what;
    }

    PixelResult Shade(bool tinted, bool overlaid = false)
    {
        const uint32_t bools[4] = {(tinted ? 1u << (kTintSwitch - kFirstSwitch) : 0u) |
                                   (overlaid ? 1u << (kOverlaySwitch - kFirstSwitch) : 0u)};
        PixelResult result;
        std::string why;
        if (!RunPixelShader(code, bools, switches, all, &result, &why))
            Fail(why);
        return result;
    }

    void ReadSwitches(const PixelResult& result)
    {
        for (uint32_t i = 0; i < 128; ++i)
        {
            if (!(result.boolsRead[i / 32] >> (i % 32) & 1))
                continue;
            const uint32_t number = kFirstSwitch + i;
            if (number == kExposureSwitch)
                material.exposed = true;
            else if (number == kGreySwitch)
                material.greys = true;
            else if (number == kOverlaySwitch)
                material.overlaid = true;
            else if (number == kFirstLightSwitch)
                material.nearLit = true;
            else if (number != kTintSwitch)
                Fail(std::format("the switch {}", number));
        }
    }

    // The overlay's coordinates are an interpolator's x and y, five times over the surface and moving with the clock.
    void Overlay(ExpressionId alpha)
    {
        const ExpressionId texture = Find(alpha, [](const Expression& e) {
            return e.op == ExpressionOp::Texture && e.data >> 4 == kOverlayTexture;
        });
        if (texture == kNoExpression)
        {
            Fail("an overlay without its texture");
            return;
        }
        MaterialRead read;
        read.kind = MaterialReadKind::Overlay;
        read.constant = kOverlayTexture;
        for (uint32_t i = 0; i < 2; ++i)
        {
            const ExpressionId input = Find(all[texture].parts[i], [](const Expression& e) { return e.op == ExpressionOp::Input; });
            const ExpressionId clock = all.Leaf(ExpressionOp::Constant, kClock * 4 + i);
            if (input == kNoExpression || all[texture].parts[i] != all.Sum(all.Times(kOverlayRepeats, input), clock))
            {
                Fail("an overlay in another place: " + all.Text(texture));
                return;
            }
            read.input = static_cast<uint8_t>(all[input].data >> 2);
            read.components |= static_cast<uint8_t>((all[input].data & 3) << (i * 2));
        }
        material.reads.push_back(read);
    }

    // ---- Looking through expressions.

    void Walk(ExpressionId id, const std::function<void(ExpressionId)>& visit, std::set<ExpressionId>& seen)
    {
        if (!seen.insert(id).second)
            return;
        visit(id);
        const std::vector<ExpressionId> parts = all[id].parts;
        for (const ExpressionId part : parts)
            Walk(part, visit, seen);
    }

    ExpressionId Find(ExpressionId id, const std::function<bool(const Expression&)>& test)
    {
        ExpressionId found = kNoExpression;
        std::set<ExpressionId> seen;
        Walk(id, [&](ExpressionId at) { found = found == kNoExpression && test(all[at]) ? at : found; }, seen);
        return found;
    }

    bool IsConstant(ExpressionId id, uint32_t number, uint32_t component) const
    {
        return all[id].op == ExpressionOp::Constant && all[id].data == number * 4 + component;
    }

    bool IsName(ExpressionId id, uint32_t name) const
    {
        return all[id].op == ExpressionOp::Name && all[id].data >> 2 == name;
    }

    // The three factors beside a constant's or a name's x, y and z in a dot product with it.
    std::optional<std::array<ExpressionId, 3>> DotWith(ExpressionId id, ExpressionOp op, uint32_t data)
    {
        const Expression e = all[id];
        if (e.op != ExpressionOp::Sum || e.parts.size() != 3 || e.number != 0.0)
            return std::nullopt;
        std::array<ExpressionId, 3> others = {kNoExpression, kNoExpression, kNoExpression};
        for (const ExpressionId term : all.Terms(id))
        {
            double number = 1.0;
            std::vector<ExpressionId> factors = all.Factors(term, &number);
            const auto at = std::ranges::find_if(factors, [&](ExpressionId f)
                                                 { return all[f].op == op && all[f].data >> 2 == data; });
            if (at == factors.end())
                return std::nullopt;
            const uint32_t component = all[*at].data & 3;
            factors.erase(at);
            factors.push_back(all.Number(number));
            if (component > 2 || others[component] != kNoExpression)
                return std::nullopt;
            others[component] = all.Product(factors);
        }
        return others;
    }

    // Paint can change the normal, which then has the same names where nothing is painted.
    void NameShared()
    {
        const PixelResult painted = Shade(false);
        std::map<ExpressionId, uint32_t> names;
        if (switches.painted)
        {
            switches.unpainted = true;
            names = SharedNames(Shade(false));
            switches.unpainted = false;
            std::swap(longNormal, unpaintedLongNormal);
            std::swap(bumped, unpaintedBumped);
            hasNormal = false;
        }
        names.merge(SharedNames(painted));
        all.NameParts(names);
    }

    // The normal is what the sun and the fill light meet, and the eye's direction starts from its constant.
    std::map<ExpressionId, uint32_t> SharedNames(const PixelResult& result)
    {
        std::map<ExpressionId, uint32_t> names;
        std::set<ExpressionId> seen;
        for (const uint32_t direction : {kFillDirection, kSunDirection})
        {
            for (const ExpressionId colour : result.colour)
                Walk(colour,
                     [&](ExpressionId id)
                     {
                         const auto others = hasNormal ? std::nullopt : DotWith(id, ExpressionOp::Constant, direction);
                         if (!others)
                             return;
                         hasNormal = true;
                         normal = *others;
                     },
                     seen);
            seen.clear();
        }
        for (const ExpressionId colour : result.colour)
            Walk(colour,
                 [&](ExpressionId id)
                 {
                     if (!hasNormal && all[id].op == ExpressionOp::ReciprocalRoot)
                         FindBumps(id);
                 },
                 seen);
        seen.clear();
        for (uint32_t i = 0; i < 3 && hasNormal; ++i)
        {
            double number = 1.0;
            for (const ExpressionId f : all.Factors(normal[i], &number))
                if (all[f].op == ExpressionOp::Sum)
                    longNormal[i] = f;
        }
        for (uint32_t i = 0; i < 3 && hasNormal; ++i)
            names[normal[i]] = Name_Normal * 4 + i;

        // The slot's colour, faded in by its mask: 1 + (colour - 1) * mask.
        for (uint32_t i = 0; i < 3 && switches.mask != kNoExpression; ++i)
        {
            Walk(result.colour[i],
                 [&](ExpressionId id)
                 {
                     const Expression& e = all[id];
                     if (e.op != ExpressionOp::Sum || e.number != 1.0 || e.parts.size() != 2)
                         return;
                     const auto mask = std::ranges::find(e.parts, switches.mask);
                     if (mask != e.parts.end() && e.factors[static_cast<size_t>(mask - e.parts.begin())] == -1.0)
                         names[id] = Name_Recolour * 4 + i;
                 },
                 seen);
            seen.clear();
        }
        std::map<ExpressionId, uint32_t> eyes;
        for (const ExpressionId colour : result.colour)
            Walk(colour, [&](ExpressionId id) { FindEye(id, eyes); }, seen);
        names.insert(eyes.begin(), eyes.end());
        return names;
    }

    // Without any light, a bumped normal is still known by its height, where it's normalized. The rows of its frame are in
    // three interpolators that follow each other: z's, x's and y's.
    void FindBumps(ExpressionId length)
    {
        const std::vector<ExpressionId> squares = all.Terms(all[length].parts[0]);
        if (squares.size() != 3)
            return;
        std::vector<std::pair<uint32_t, ExpressionId>> found;
        for (const ExpressionId square : squares)
        {
            double number = 1.0;
            const std::vector<ExpressionId> factors = all.Factors(square, &number);
            if (factors.size() != 2 || factors[0] != factors[1] || all[factors[0]].op != ExpressionOp::Sum || !HasHeight(factors[0]))
                return;
            found.push_back({RowOf(factors[0]), all.Product(factors[0], length)});
        }
        std::ranges::sort(found);
        hasNormal = true;
        for (size_t i = 0; i < 3; ++i)
            normal[i] = found[(i + 1) % 3].second;
    }

    bool HasHeight(ExpressionId sum)
    {
        double number = 1.0;
        for (const ExpressionId term : all.Terms(sum))
            for (const ExpressionId f : all.Factors(term, &number))
                if (all[f].op == ExpressionOp::SquareRoot)
                    return true;
        return false;
    }

    void FindEye(ExpressionId id, std::map<ExpressionId, uint32_t>& names)
    {
        if (all[id].op != ExpressionOp::Product)
            return;
        double number = 1.0;
        const std::vector<ExpressionId> factors = all.Factors(id, &number);
        for (const ExpressionId f : factors)
        {
            const Expression e = all[f];
            if (e.op == ExpressionOp::Constant && e.data >> 2 >= kFirstShadowRow && e.data >> 2 <= kLastShadowRow)
                for (const ExpressionId other : factors)
                    if (all[other].op == ExpressionOp::Input && (all[other].data & 3) == (e.data & 3))
                        SetInput(&material.position, all[other].data >> 2);
            if (e.op != ExpressionOp::Sum || e.parts.size() != 2)
                continue;
            const uint32_t from = all[e.parts[0]].op == ExpressionOp::Constant ? 0 : 1;
            const Expression& eye = all[e.parts[from]];
            const Expression& place = all[e.parts[1 - from]];
            if (eye.op != ExpressionOp::Constant || eye.data >> 2 != kEye || place.op != ExpressionOp::Input)
                continue;
            SetInput(&material.position, place.data >> 2);
            const uint32_t component = eye.data & 3;
            for (const ExpressionId length : factors)
                if (all[length].op == ExpressionOp::ReciprocalRoot)
                    names[all.Product(f, length)] = Name_ToEye * 4 + component;
        }
    }

    void SetInput(uint8_t* place, uint32_t input)
    {
        if (*place != Material::kNoInput && *place != input)
            Fail("two interpolators for one thing");
        *place = static_cast<uint8_t>(input);
    }

    // ---- The expressions with the shared lighting and the texture reads as names.

    ExpressionId Rewrite(ExpressionId id)
    {
        if (const auto known = rewritten.find(id); known != rewritten.end())
            return known->second;
        const ExpressionId out = RewriteNew(id);
        rewritten[id] = out;
        return out;
    }

    ExpressionId RewriteNew(ExpressionId id)
    {
        const Expression e = all[id];
        if (e.op == ExpressionOp::Sum)
        {
            if (e.parts.size() >= 4 && std::ranges::all_of(e.factors, [](double f) { return f == 0.125; }))
            {
                material.shadowed = true;
                const auto hasBias = [&](uint32_t component)
                {
                    return Find(id, [&](const Expression& x) {
                               return x.op == ExpressionOp::Constant && x.data == kShadowBiases * 4 + component;
                           }) != kNoExpression;
                };
                material.biases = static_cast<uint8_t>(hasBias(0) ? 2 : hasBias(1) || hasBias(2) || hasBias(3));
                return all.Leaf(ExpressionOp::Name, Name_Visibility * 4);
            }
            std::vector<ExpressionId> terms = {all.Number(e.number)};
            for (size_t i = 0; i < e.parts.size(); ++i)
                terms.push_back(all.Times(e.factors[i], Rewrite(e.parts[i])));
            return all.Sum(terms);
        }
        if (e.op == ExpressionOp::Product)
        {
            std::vector<ExpressionId> factors = {all.Number(e.number)};
            for (const ExpressionId part : e.parts)
                factors.push_back(Rewrite(part));
            return all.Product(factors);
        }
        if (e.op == ExpressionOp::Texture)
            return ReadTexture(id);
        if (e.op == ExpressionOp::Saturate)
        {
            if (IsLight(e.parts[0], kSunDirection))
                return all.Leaf(ExpressionOp::Name, Name_Sun * 4);
            if (IsLight(e.parts[0], kFillDirection))
                return all.Leaf(ExpressionOp::Name, Name_Fill * 4);
        }
        if (e.op == ExpressionOp::Exponential)
        {
            double number = 1.0;
            std::vector<ExpressionId> factors = all.Factors(e.parts[0], &number);
            const auto log =
                std::ranges::find_if(factors, [&](ExpressionId f) { return all[f].op == ExpressionOp::Logarithm; });
            if (log == factors.end())
                return id;
            factors.erase(log);
            std::erase_if(factors, [&](ExpressionId f) { return Roughness(f); });
            factors.push_back(all.Number(number));
            const std::optional<MaterialValue> gloss = Value({all.Product(factors)});
            if (!gloss || (hasGloss && material.gloss != *gloss))
                Fail("a gloss that isn't a constant: " + all.Text(all.Product(factors)));
            else
                material.gloss = *gloss;
            hasGloss = true;
            return all.Leaf(ExpressionOp::Name, Name_Gleam * 4);
        }
        if (e.parts.empty())
            return id;
        std::vector<ExpressionId> parts;
        for (const ExpressionId part : e.parts)
            parts.push_back(Rewrite(part));
        return all.Make(e.op, parts, e.data);
    }

    // A texture's channel to some power, which is 2 to the power of its logarithm times that.
    bool Roughness(ExpressionId id)
    {
        if (all[id].op != ExpressionOp::Exponential)
            return false;
        double power = 1.0;
        const std::vector<ExpressionId> factors = all.Factors(all[id].parts[0], &power);
        if (factors.size() != 1 || all[factors[0]].op != ExpressionOp::Logarithm)
            return false;
        const auto base = Term(Rewrite(all[factors[0]].parts[0]));
        const auto term = base ? Together({*base, *base, *base}) : std::nullopt;
        if (!term || (material.roughnessPower != 0.0 && material.roughness != *term))
            return false;
        material.roughness = *term;
        material.roughnessPower = power;
        return true;
    }

    bool IsLight(ExpressionId id, uint32_t direction)
    {
        const auto others = DotWith(id, ExpressionOp::Constant, direction);
        return others && IsName((*others)[0], Name_Normal);
    }

    // ---- Texture reads.

    ExpressionId ReadTexture(ExpressionId id)
    {
        const Expression e = all[id];
        MaterialRead read;
        read.constant = static_cast<uint8_t>(e.data >> 4);
        const uint32_t dimension = e.data >> 2 & 3;
        const std::string trouble = Coordinates(e, dimension, &read);
        if ((!trouble.empty() && !Leftover(e, &read)) || !Paint(e, &read))
            Fail(trouble + ": " + all.Text(id, 9));
        const auto known = std::ranges::find(material.reads, read);
        const auto index = static_cast<uint32_t>(known - material.reads.begin());
        if (known == material.reads.end())
            material.reads.push_back(read);
        return all.Leaf(ExpressionOp::Texture, index * 16 + (e.data & 3));
    }

    std::string Coordinates(const Expression& e, uint32_t dimension, MaterialRead* read)
    {
        const Expression u = all[e.parts[0]];
        if (dimension == 3)
        {
            read->kind = MaterialReadKind::Cube;
            return "";
        }
        if (dimension == 0)
            return "a 1D texture";
        const Expression v = all[e.parts[1]];
        const bool isPlain = u.op == ExpressionOp::Input && v.op == ExpressionOp::Input && u.data >> 2 == v.data >> 2;
        if (isPlain)
        {
            read->input = static_cast<uint8_t>(u.data >> 2);
            read->components = static_cast<uint8_t>((u.data & 3) | (v.data & 3) << 2);
            if (dimension == 1)
                return "";
            const auto depth = Value({e.parts[2]});
            read->kind = MaterialReadKind::Volume;
            read->offset = depth.value_or(MaterialValue{});
            return depth ? "" : "a volume texture's third coordinate";
        }
        if (dimension == 2)
            return "a volume texture's coordinates";
        if (IsMirror(e.parts[0], 0) && IsMirror(e.parts[1], 1))
        {
            read->kind = MaterialReadKind::Mirror;
            return "";
        }
        if (u.op == ExpressionOp::Sum && u.parts.size() == 2 && v.op == ExpressionOp::Sum && v.parts.size() == 2)
            return Parallax(e, read) ? "" : "a parallax";
        read->kind = MaterialReadKind::Facing;
        read->saturated = u.op == ExpressionOp::Saturate;
        return Facing(read->saturated ? u.parts[0] : e.parts[0], read) ? "" : "texture coordinates";
    }

    // 0.5 + 0.5 * dot(the mirrored view, a row of the camera's matrix)
    bool IsMirror(ExpressionId id, uint32_t row)
    {
        const Expression e = all[id];
        if (e.op != ExpressionOp::Sum || e.parts.size() != 3 || e.number != 0.5)
            return false;
        for (size_t i = 0; i < 3; ++i)
        {
            double number = 1.0;
            const std::vector<ExpressionId> factors = all.Factors(e.parts[i], &number);
            if (e.factors[i] != 0.5 || std::ranges::none_of(factors, [&](ExpressionId f) {
                    return all[f].op == ExpressionOp::Constant && all[f].data >> 2 == kViewRows + row;
                }))
                return false;
        }
        return true;
    }

    // uv + normalize(view).xy * (height * scale + offset)
    bool Parallax(const Expression& e, MaterialRead* read)
    {
        read->kind = MaterialReadKind::Parallax;
        ExpressionId scales[2] = {};
        ExpressionId offsets[2] = {};
        for (uint32_t i = 0; i < 2; ++i)
        {
            const Expression sum = all[e.parts[i]];
            const uint32_t own = all[sum.parts[0]].op == ExpressionOp::Input ? 0 : 1;
            const Expression& input = all[sum.parts[own]];
            if (input.op != ExpressionOp::Input || sum.number != 0.0 || (i && input.data >> 2 != read->input))
                return false;
            read->input = static_cast<uint8_t>(input.data >> 2);
            read->components |= static_cast<uint8_t>((input.data & 3) << (i * 2));
            double number = 1.0;
            std::vector<ExpressionId> rest;
            for (const ExpressionId f : all.Factors(sum.parts[1 - own], &number))
            {
                if (all[f].op == ExpressionOp::Input && (all[f].data & 3) == i)
                    SetInput(&material.view, all[f].data >> 2);
                else if (all[f].op != ExpressionOp::ReciprocalRoot)
                    rest.push_back(f);
            }
            rest.push_back(all.Number(number * sum.factors[1 - own]));
            if (!Height(Rewrite(all.Product(rest)), read, &scales[i], &offsets[i]))
                return false;
        }
        const auto scale = Value({scales[0], scales[1], scales[1]});
        const auto offset = Value({offsets[0], offsets[1], offsets[1]});
        read->scale = scale.value_or(MaterialValue{});
        read->offset = offset.value_or(MaterialValue{});
        return scale && offset;
    }

    // (a texture's channel * scale + offset) * scales + offsets, the latter two for one of the coordinates.
    bool Height(ExpressionId id, MaterialRead* read, ExpressionId* scale, ExpressionId* offset)
    {
        std::vector<ExpressionId> offsets;
        std::vector<ExpressionId> scales;
        std::optional<Affine> height;
        for (const ExpressionId term : all.Terms(id))
        {
            if (IsValue(term))
            {
                offsets.push_back(term);
                continue;
            }
            double number = 1.0;
            const std::vector<ExpressionId> factors = all.Factors(term, &number);
            scales.push_back(all.Number(number));
            for (const ExpressionId f : factors)
            {
                if (IsValue(f))
                    scales.push_back(f);
                else if (height)
                    return false;
                else if (height = Term(f); !height)
                    return false;
            }
        }
        *scale = all.Product(scales);
        *offset = all.Sum(offsets);
        const auto term = height ? Together({*height, *height, *height}) : std::nullopt;
        if (!term || term->source != MaterialSource::Texture || (read->height.source != MaterialSource::None && read->height != *term))
            return false;
        read->height = *term;
        return true;
    }

    struct Direction
    {
        MaterialDirection kind = MaterialDirection::Layers;
        uint32_t input = 0;
        uint32_t component = 0;
        ExpressionId is = 0;

        bool SameAs(const Direction& other) const { return kind == other.kind && input == other.input; }
    };

    // The directions that one term of a dot product has a component of, and the rest of it.
    struct DirectionTerm
    {
        std::vector<Direction> directions;
        std::vector<ExpressionId> rest;
    };

    Direction DirectionOf(ExpressionId id)
    {
        const Expression& e = all[id];
        const uint32_t component = e.data & 3;
        if (e.op == ExpressionOp::Input && e.data >> 2 != kColourInput)
            return {MaterialDirection::Input, e.data >> 2, component, id};
        if (e.op == ExpressionOp::Name)
            return {e.data >> 2 == Name_ToEye ? MaterialDirection::ToEye : MaterialDirection::Normal, 0, component, id};
        for (uint32_t i = 0; i < 3; ++i)
        {
            if (hasNormal && (id == longNormal[i] || id == unpaintedLongNormal[i]))
                return {MaterialDirection::LongNormal, 0, i, id};
            if (hasNormal && (id == bumped[i] || id == unpaintedBumped[i]))
                return {MaterialDirection::Bumps, 0, i, id};
        }
        return {MaterialDirection::Layers, 0, 0, id};
    }

    DirectionTerm DirectionsOf(ExpressionId term)
    {
        double number = 1.0;
        DirectionTerm out;
        std::vector<ExpressionId> roots;
        for (const ExpressionId f : all.Factors(term, &number))
        {
            const Direction direction = DirectionOf(f);
            if (direction.kind != MaterialDirection::Layers)
                out.directions.push_back(direction);
            else
                (all[f].op == ExpressionOp::ReciprocalRoot ? roots : out.rest).push_back(f);
        }
        out.rest.push_back(all.Number(number));
        for (const ExpressionId root : roots)
        {
            const ExpressionId from = Find(root, [](const Expression& e) { return e.op == ExpressionOp::Input; });
            const auto raw = std::ranges::find_if(out.directions, [&](const Direction& d) {
                return d.kind == MaterialDirection::Input && from != kNoExpression && d.input == all[from].data >> 2;
            });
            if (raw != out.directions.end())
                raw->kind = MaterialDirection::NormalizedInput;
            else
                out.rest.push_back(root);
        }
        std::ranges::sort(out.directions, {}, [](const Direction& d) { return static_cast<uint32_t>(d.kind) * 32 + d.input; });
        return out;
    }

    // scale * dot(a, b), as the terms of its x, y and z.
    bool Facing(ExpressionId id, MaterialRead* read)
    {
        ExpressionId channels[3] = {all.Number(0.0), all.Number(0.0), all.Number(0.0)};
        std::vector<Direction> directions = {{MaterialDirection::ToEye}};
        if (all[id].op != ExpressionOp::Number)
        {
            const std::vector<ExpressionId> ids = all.Terms(id);
            read->flat = ids.size() == 2;
            if (ids.size() != 3 && ids.size() != 2)
                return false;
            std::vector<DirectionTerm> terms;
            for (const ExpressionId term : ids)
                terms.push_back(DirectionsOf(term));
            const auto count = [](const DirectionTerm& t) { return t.directions.size(); };
            const size_t fewest = count(*std::ranges::min_element(terms, {}, count));
            if (!fewest || fewest > 2)
                return false;
            for (DirectionTerm& term : terms)
            {
                // The third component of a direction that is otherwise layers can be an interpolator's.
                for (; term.directions.size() > fewest; term.directions.pop_back())
                {
                    if (term.directions.back().kind != MaterialDirection::Input || term.directions.back().component != 2)
                        return false;
                    read->axisDepth = static_cast<uint8_t>(1 + term.directions.back().input);
                }
                const uint32_t component = term.directions[0].component;
                for (size_t i = 0; i < fewest; ++i)
                    if (!term.directions[i].SameAs(terms[0].directions[i]) || term.directions[i].component != component)
                        return false;
                if (component > (read->flat ? 1u : 2u))
                    return false;
                channels[component] = all.Product(term.rest);
            }
            directions = terms[0].directions;
        }
        for (size_t i = 0; i < directions.size(); ++i)
        {
            read->directions[i] = directions[i].kind;
            read->directionInputs[i] = static_cast<uint8_t>(directions[i].input);
        }
        if (directions.size() == 2)
        {
            read->facingScale = all[channels[0]].number;
            return all[channels[0]].op == ExpressionOp::Number && channels[0] == channels[1] &&
                   (read->flat || channels[0] == channels[2]);
        }
        read->directions[1] = MaterialDirection::Layers;
        if (read->axisDepth)
            channels[2] = channels[1];
        const auto layers = Layers({Rewrite(channels[0]), Rewrite(channels[1]), Rewrite(channels[2])});
        if (!layers)
            return false;
        read->axis = *layers;
        return true;
    }

    // The same read when the switches are as they now are.
    ExpressionId SameRead(const Expression& e)
    {
        const PixelResult other = Shade(false);
        for (const ExpressionId colour : other.colour)
        {
            const ExpressionId found = Find(colour, [&](const Expression& x) {
                return x.op == ExpressionOp::Texture && x.data >> 2 == e.data >> 2 && all[x.parts[0]].op != ExpressionOp::Input;
            });
            if (found != kNoExpression)
                return found;
        }
        return kNoExpression;
    }

    // Has the direction that a read keeps first.
    bool PutFirst(MaterialDirection kind, uint8_t input, ExpressionId dot, MaterialRead* read)
    {
        if (all.IsNumber(dot, 0.0)) // nothing was in the other's registers
        {
            read->directions[0] = kind;
            read->directionInputs[0] = input;
        }
        if (read->directions[0] == kind && read->directionInputs[0] == input)
            return true;
        std::swap(read->directions[0], read->directions[1]);
        std::swap(read->directionInputs[0], read->directionInputs[1]);
        return read->directions[0] == kind && read->directionInputs[0] == input && read->axis.empty();
    }

    // Some directions are the paint's colour, in registers that hold something else where nothing is painted.
    bool Paint(const Expression& e, MaterialRead* read)
    {
        const MaterialTerm paint = read->axis.empty() ? MaterialTerm{} : read->axis.front().term;
        if (paint.source != MaterialSource::Texture || material.reads[paint.read].constant != kPaintTexture)
            return true;
        MaterialRead other;
        other.constant = read->constant;
        switches.unpainted = true;
        const ExpressionId found = SameRead(e);
        const bool known = found != kNoExpression &&
                           (Coordinates(all[found], 1, &other).empty() || Leftover(all[found], &other)) &&
                           PutFirst(read->directions[0], read->directionInputs[0], all[found].parts[0], &other);
        switches.unpainted = false;
        other.saturated = read->saturated;
        other.paint = static_cast<uint8_t>(1 + paint.read);
        *read = other;
        return known;
    }

    // The same read without the slot's colour, with what that left of one of its directions.
    bool Leftover(const Expression& e, MaterialRead* read)
    {
        const auto has = [&](ExpressionId id, ExpressionOp op, uint32_t constant)
        { return Find(id, [&](const Expression& x) { return x.op == op && x.data >> 2 == constant; }) != kNoExpression; };
        if (switches.mask == kNoExpression || !has(e.parts[0], ExpressionOp::Constant, kSlotColour))
            return false;
        const ExpressionId dot = all[e.parts[0]].op == ExpressionOp::Saturate ? all[e.parts[0]].parts[0] : e.parts[0];
        const std::vector<Direction> kept = DirectionsOf(all.Terms(dot)[0]).directions;
        if (kept.size() != 1)
            return false;
        switches.recoloured = false;
        const ExpressionId found = SameRead(e);
        switches.recoloured = true;
        const uint8_t constant = read->constant;
        *read = {};
        read->constant = constant;
        if (found == kNoExpression || !Coordinates(all[found], 1, read).empty() || read->kind != MaterialReadKind::Facing)
            return false;
        read->saturated = all[e.parts[0]].op == ExpressionOp::Saturate;
        read->leftover = has(e.parts[0], ExpressionOp::Fraction, 0) ? MaterialLeftover::Hues : MaterialLeftover::Shades;
        return PutFirst(kept[0].kind, static_cast<uint8_t>(kept[0].input), all[found].parts[0], read);
    }

    // The interpolator that a normal is only the normalized value of.
    uint32_t OwnNormal(const std::array<ExpressionId, 3>& axis)
    {
        uint32_t input = Material::kNoInput;
        for (uint32_t i = 0; i < 3; ++i)
        {
            double number = 1.0;
            const std::vector<ExpressionId> factors = all.Factors(axis[i], &number);
            if (factors.size() != 2 || number != 1.0)
                return Material::kNoInput;
            const uint32_t at = all[factors[0]].op == ExpressionOp::Input ? 0 : 1;
            const Expression& e = all[factors[at]];
            if (e.op != ExpressionOp::Input || (e.data & 3) != i ||
                all[factors[1 - at]].op != ExpressionOp::ReciprocalRoot || (i && e.data >> 2 != input))
                return Material::kNoInput;
            input = e.data >> 2;
        }
        return input;
    }

    // ---- Values and terms.

    struct ChannelValue
    {
        double number = 0.0;
        double scale = 0.0;
        std::vector<uint32_t> constants; // register * 4 + component
    };

    std::optional<ChannelValue> OneValue(ExpressionId id)
    {
        ChannelValue value;
        const Expression e = all[id];
        if (e.op == ExpressionOp::Number)
        {
            value.number = e.number;
            return value;
        }
        ExpressionId product = id;
        double factor = 1.0;
        if (e.op == ExpressionOp::Sum)
        {
            if (e.parts.size() != 1)
                return std::nullopt;
            value.number = e.number;
            product = e.parts[0];
            factor = e.factors[0];
        }
        const std::vector<ExpressionId> factors = all.Factors(product, &value.scale);
        value.scale *= factor;
        for (const ExpressionId f : factors)
        {
            if (all[f].op != ExpressionOp::Constant)
                return std::nullopt;
            value.constants.push_back(all[f].data);
        }
        std::ranges::sort(value.constants);
        if (value.constants.size() > 2)
            return std::nullopt;
        return value;
    }

    bool IsValue(ExpressionId id) { return OneValue(id).has_value(); }

    // One value of the three channels', which may only differ in their constants' components.
    std::optional<MaterialValue> Value(std::array<ExpressionId, 3> channels)
    {
        MaterialValue out;
        std::array<double, 3> scales = {};
        size_t constants = 0;
        bool ownScales = false;
        const bool ownNumbers = channels[0] != channels[1] || channels[0] != channels[2];
        for (uint32_t i = 0; i < 3; ++i)
        {
            auto value = OneValue(channels[i]);
            if (!value)
                return std::nullopt;
            if (ownNumbers && all[channels[i]].op == ExpressionOp::Number)
                std::swap(value->number, value->scale);
            scales[i] = value->scale;
            constants = value->constants.size();
            MaterialValue one;
            one.number = value->number;
            one.scale = value->scale;
            for (size_t k = 0; k < value->constants.size(); ++k)
            {
                one.registers[k] = static_cast<uint8_t>(value->constants[k] >> 2);
                out.swizzles[k] |= static_cast<uint8_t>((value->constants[k] & 3) << (i * 2));
            }
            const auto differs = [](double a, double b) { return std::abs(a - b) > 1e-6 * std::max(1.0, std::abs(a)); };
            if (i && (differs(one.number, out.number) || one.registers[0] != out.registers[0] ||
                      one.registers[1] != out.registers[1]))
                return std::nullopt;
            ownScales |= i && differs(one.scale, out.scale);
            if (!i)
            {
                out.number = one.number;
                out.scale = one.scale;
                out.registers[0] = one.registers[0];
                out.registers[1] = one.registers[1];
            }
        }
        if (ownScales)
        {
            if (constants == 2)
                return std::nullopt;
            const auto known = std::ranges::find(material.literals, scales);
            out.registers[constants] =
                static_cast<uint8_t>(MaterialValue::kFirstLiteral + (known - material.literals.begin()));
            out.swizzles[constants] = kOwnChannels;
            out.scale = 1.0;
            if (known == material.literals.end())
                material.literals.push_back(scales);
        }
        return out;
    }

    std::optional<MaterialValue> Value(std::initializer_list<ExpressionId> one)
    {
        return Value(std::array{*one.begin(), one.size() > 1 ? *(one.begin() + 1) : *one.begin(),
                                one.size() > 2 ? *(one.begin() + 2) : *one.begin()});
    }

    bool IsSource(ExpressionId id) const
    {
        const Expression& e = all[id];
        return e.op == ExpressionOp::Texture || (e.op == ExpressionOp::Input && e.data >> 2 == kColourInput) ||
               (e.op == ExpressionOp::Name &&
                (e.data >> 2 == Name_ToEye || e.data >> 2 == Name_Normal || e.data >> 2 == Name_Recolour));
    }

    std::optional<Affine> Term(ExpressionId id)
    {
        const Expression e = all[id];
        if (e.op == ExpressionOp::Saturate)
        {
            auto inner = Term(e.parts[0]);
            if (!inner || inner->saturated)
                return std::nullopt;
            inner->saturated = true;
            return inner;
        }
        Affine out;
        out.scale = all.Number(0.0);
        std::vector<ExpressionId> offsets;
        for (const ExpressionId term : all.Terms(id))
        {
            if (IsValue(term))
            {
                offsets.push_back(term);
                continue;
            }
            double number = 1.0;
            std::vector<ExpressionId> factors = all.Factors(term, &number);
            const auto source = std::ranges::find_if(factors, [&](ExpressionId f) { return IsSource(f); });
            if (source == factors.end() || (out.source != kNoExpression && out.source != *source))
                return std::nullopt;
            out.source = *source;
            factors.erase(source);
            factors.push_back(all.Number(number));
            const ExpressionId scale = all.Product(factors);
            out.scale = all.Sum(out.scale, scale);
        }
        out.offset = all.Sum(offsets);
        if (!IsValue(out.scale) || !IsValue(out.offset))
            return std::nullopt;
        return out;
    }

    // ---- Layers.

    // Text that sorts a channel's factors as the others' sort: the channel's own component is a p.
    std::string Order(ExpressionId id, uint32_t channel)
    {
        const Expression e = all[id];
        std::string out = std::format("{}:", static_cast<uint32_t>(e.op));
        if (e.op == ExpressionOp::Number)
            return out + std::format("{:.5g}", e.number);
        if (e.op == ExpressionOp::Sum || e.op == ExpressionOp::Product)
        {
            std::vector<std::string> parts;
            for (size_t i = 0; i < e.parts.size(); ++i)
                parts.push_back((e.factors.empty() ? "" : std::format("{:.5g}*", e.factors[i])) + Order(e.parts[i], channel));
            std::ranges::sort(parts);
            out += std::format("{:.5g}(", e.number);
            for (const std::string& part : parts)
                out += part + " ";
            return out + ")";
        }
        out += std::format("{:03}.{}", e.data >> 2,
                           channel == kNoChannel ? '?' : (e.data & 3) == channel ? 'p' : "xyzw"[e.data & 3]);
        for (const ExpressionId part : e.parts)
            out += "," + Order(part, channel);
        return out;
    }

    // A scalar that happens to be the channel's own component only matters between those that are alike otherwise.
    void Sort(std::vector<ExpressionId>& ids, uint32_t channel)
    {
        std::ranges::stable_sort(ids, {}, [&](ExpressionId id) { return std::pair(Order(id, kNoChannel), Order(id, channel)); });
    }

    const std::optional<Steps>& Chain(ExpressionId id, uint32_t channel, uint32_t depth = 0)
    {
        const auto [place, added] = chains.try_emplace({id, channel});
        if (added && depth <= kMostDepth)
        {
            std::optional<Steps> steps = NewChain(id, channel, depth);
            return chains[{id, channel}] = std::move(steps);
        }
        return place->second;
    }

    std::optional<Steps> NewChain(ExpressionId id, uint32_t channel, uint32_t depth)
    {
        if (const auto term = Term(id))
            return Steps{{MaterialOperation::Set, *term, std::nullopt}};
        if (all[id].op == ExpressionOp::Product)
            return ProductChain(id, channel, depth);
        if (all[id].op == ExpressionOp::Sum)
            return SumChain(id, channel, depth);
        return std::nullopt;
    }

    std::optional<Steps> ProductChain(ExpressionId id, uint32_t channel, uint32_t depth)
    {
        double number = 1.0;
        std::vector<ExpressionId> factors = all.Factors(id, &number);
        Sort(factors, channel);
        std::vector<ExpressionId> constants;
        if (number != 1.0)
            constants.push_back(all.Number(number));
        std::vector<ExpressionId> terms;
        std::vector<ExpressionId> others;
        Steps fades;
        for (const ExpressionId f : factors)
        {
            if (IsValue(f))
                constants.push_back(f);
            else if (Term(f))
                terms.push_back(f);
            else if (const auto fade = Fade(f, channel))
                fades.push_back(*fade);
            else
                others.push_back(f);
        }
        if (others.size() > 1)
            return std::nullopt;
        Steps steps;
        if (!others.empty())
        {
            const std::optional<Steps> inner = Chain(others[0], channel, depth + 1);
            if (!inner)
                return std::nullopt;
            steps = *inner;
        }
        else if (!terms.empty())
        {
            std::vector<ExpressionId> whole = constants;
            whole.push_back(terms[0]);
            const auto together = Term(all.Product(whole));
            steps.push_back({MaterialOperation::Set, together ? *together : *Term(terms[0]), std::nullopt});
            if (together)
                constants.clear();
            terms.erase(terms.begin());
        }
        for (const ExpressionId term : terms)
            steps.push_back({MaterialOperation::Multiply, *Term(term), std::nullopt});
        while (!constants.empty())
        {
            size_t taken = constants.size();
            while (!IsValue(all.Product(std::span(constants).first(taken))))
                --taken;
            const auto term = Term(all.Product(std::span(constants).first(taken)));
            steps.push_back({steps.empty() ? MaterialOperation::Set : MaterialOperation::Multiply, *term, std::nullopt});
            constants.erase(constants.begin(), constants.begin() + static_cast<ptrdiff_t>(taken));
        }
        if (steps.empty())
            steps.push_back({MaterialOperation::Set, *Term(all.Number(1.0)), std::nullopt});
        steps.insert(steps.end(), fades.begin(), fades.end());
        return steps;
    }

    static std::vector<ExpressionId> Without(std::vector<ExpressionId> items, ExpressionId one)
    {
        items.erase(std::ranges::find(items, one));
        return items;
    }

    // 1 + (term - 1) * mask
    std::optional<Step> Fade(ExpressionId id, uint32_t channel)
    {
        const Expression e = all[id];
        if (e.op != ExpressionOp::Sum || e.number == 0.0)
            return std::nullopt;
        const ExpressionId one = all.Number(1.0);
        std::vector<ExpressionId> terms = all.Terms(id);
        Sort(terms, channel);
        for (const ExpressionId term : terms)
        {
            double number = 1.0;
            std::vector<ExpressionId> factors = all.Factors(term, &number);
            Sort(factors, channel);
            for (const ExpressionId f : factors)
            {
                const auto mask = IsValue(f) ? std::nullopt : Term(f);
                if (!mask)
                    continue;
                const ExpressionId rest = all.Sum(id, all.Times(-1.0, term));
                std::vector<ExpressionId> left = Without(factors, f);
                left.push_back(all.Number(number));
                const ExpressionId times = all.Product(left);
                std::optional<Affine> towards;
                if (rest == one)
                    towards = Term(all.Sum(times, one));
                else if (all.Sum(rest, f) == one)
                    towards = Term(times);
                if (towards)
                    return Step{MaterialOperation::Multiply, *towards, mask};
            }
        }
        return std::nullopt;
    }

    // a + (b - a) * mask, or else a + b * mask, or a + b.
    std::optional<Steps> SumChain(ExpressionId id, uint32_t channel, uint32_t depth)
    {
        std::vector<ExpressionId> terms = all.Terms(id);
        Sort(terms, channel);
        std::optional<Steps> added;
        const auto then = [&](ExpressionId inner, Step step) -> std::optional<Steps>
        {
            std::optional<Steps> steps = Chain(inner, channel, depth + 1);
            if (steps)
                steps->push_back(std::move(step));
            return steps;
        };
        for (const ExpressionId term : terms)
        {
            double number = 1.0;
            std::vector<ExpressionId> factors = all.Factors(term, &number);
            if (factors.size() < 2)
                continue;
            Sort(factors, channel);
            const ExpressionId rest = all.Sum(id, all.Times(-1.0, term));
            for (const ExpressionId f : factors)
            {
                const auto mask = IsValue(f) ? std::nullopt : Term(f);
                if (!mask)
                    continue;
                std::vector<ExpressionId> left = Without(factors, f);
                left.push_back(all.Number(number));
                const ExpressionId times = all.Product(left);
                if (times == rest) // a * mask + a
                    return then(rest, {MaterialOperation::Multiply, *Term(all.Sum(f, all.Number(1.0))), std::nullopt});
                const ExpressionId end = all.Sum(times, rest);
                if (const auto towards = Term(end))
                {
                    if (auto steps = then(rest, {MaterialOperation::Blend, *towards, mask}))
                        return steps;
                }
                else if (const auto from = Term(rest))
                {
                    const auto turned = Term(all.Sum(all.Number(1.0), all.Times(-1.0, f)));
                    if (turned)
                        if (auto steps = then(end, {MaterialOperation::Blend, *from, turned}))
                            return steps;
                }
                const auto more = Term(times);
                if (more && !added)
                    added = then(rest, {MaterialOperation::Add, *more, mask});
            }
        }
        if (added)
            return added;
        std::vector<ExpressionId> hard;
        std::vector<ExpressionId> easy;
        for (const ExpressionId term : terms)
            (Term(term) ? easy : hard).push_back(term);
        if (hard.size() > 1)
            return std::nullopt;
        std::optional<Steps> steps;
        if (!hard.empty())
            steps = Chain(hard[0], channel, depth + 1);
        else
        {
            steps = Steps{{MaterialOperation::Set, *Term(easy[0]), std::nullopt}};
            easy.erase(easy.begin());
        }
        for (const ExpressionId term : easy)
            if (steps)
                steps->push_back({MaterialOperation::Add, *Term(term), std::nullopt});
        return steps;
    }

    std::optional<MaterialTerm> Together(const Affine (&channels)[3])
    {
        MaterialTerm out;
        const auto scale = Value({channels[0].scale, channels[1].scale, channels[2].scale});
        const auto offset = Value({channels[0].offset, channels[1].offset, channels[2].offset});
        if (!scale || !offset)
            return std::nullopt;
        out.scale = *scale;
        out.offset = *offset;
        out.saturated = channels[0].saturated;
        for (uint32_t i = 0; i < 3; ++i)
        {
            const Affine& c = channels[i];
            if (c.saturated != out.saturated || (c.source == kNoExpression) != (channels[0].source == kNoExpression))
                return std::nullopt;
            if (c.source == kNoExpression)
                continue;
            const Expression& e = all[c.source];
            const Expression& first = all[channels[0].source];
            if (e.op != first.op || e.data >> 2 != first.data >> 2)
                return std::nullopt;
            out.swizzle |= static_cast<uint8_t>((e.data & 3) << (i * 2));
            if (e.op == ExpressionOp::Texture)
            {
                out.source = MaterialSource::Texture;
                out.read = static_cast<uint8_t>(e.data >> 4);
            }
            else
                out.source = e.op == ExpressionOp::Input          ? MaterialSource::VertexColour
                             : e.data >> 2 == Name_ToEye    ? MaterialSource::ToEye
                             : e.data >> 2 == Name_Recolour ? MaterialSource::Recolour
                                                             : MaterialSource::Normal;
        }
        return out;
    }

    std::optional<MaterialLayers> Layers(const ExpressionId (&channels)[3])
    {
        std::optional<Steps> steps[3];
        const bool scalar = channels[0] == channels[1] && channels[1] == channels[2];
        for (uint32_t i = 0; i < 3; ++i)
        {
            steps[i] = Chain(channels[i], scalar ? kScalar : i);
            if (!steps[i] || steps[i]->size() != steps[0]->size())
                return std::nullopt;
        }
        MaterialLayers layers;
        for (size_t k = 0; k < steps[0]->size(); ++k)
        {
            const Step* const step[3] = {&(*steps[0])[k], &(*steps[1])[k], &(*steps[2])[k]};
            MaterialLayer layer;
            layer.operation = step[0]->operation;
            layer.masked = step[0]->mask.has_value();
            for (const Step* const s : step)
                if (s->operation != layer.operation || s->mask.has_value() != layer.masked)
                    return std::nullopt;
            const auto term = Together({step[0]->term, step[1]->term, step[2]->term});
            if (!term)
                return std::nullopt;
            layer.term = *term;
            if (layer.masked)
            {
                const auto mask = Together({*step[0]->mask, *step[1]->mask, *step[2]->mask});
                if (!mask)
                    return std::nullopt;
                layer.mask = *mask;
            }
            layers.push_back(layer);
        }
        return layers;
    }

    // ---- The parts of a pixel's colour.

    struct ChannelPart
    {
        MaterialLight light = MaterialLight::None;
        bool tinted = false;
        ExpressionId rest = 0;
    };

    bool IsDiffuse(ExpressionId id, uint32_t channel) const
    {
        const Expression& e = all[id];
        return e.op == ExpressionOp::Sum &&
               std::ranges::any_of(e.parts, [&](ExpressionId p) { return IsConstant(p, kAmbient + channel * 2, 0); });
    }

    // The slot's colour multiplies the average of itself and white into sums of several parts: (a + b) * colour + a + b
    // becomes a * (colour + 1) + b * (colour + 1).
    std::vector<ExpressionId> Apart(ExpressionId colour)
    {
        std::vector<ExpressionId> terms = all.Terms(colour);
        const std::vector<ExpressionId> before = terms;
        for (const ExpressionId term : before)
        {
            double number = 1.0;
            std::vector<ExpressionId> factors = all.Factors(term, &number);
            const auto slot = std::ranges::find_if(factors, [&](ExpressionId f) { return IsName(f, Name_Recolour); });
            if (slot == factors.end())
                continue;
            const ExpressionId more = all.Sum(*slot, all.Number(1.0));
            factors.erase(slot);
            factors.push_back(all.Number(number));
            const std::vector<ExpressionId> parts = Distributed(factors);
            if (!std::ranges::all_of(parts, [&](ExpressionId p) { return std::ranges::count(terms, p) != 0; }))
                continue;
            terms.erase(std::ranges::find(terms, term));
            for (const ExpressionId part : parts)
                *std::ranges::find(terms, part) = all.Product(part, more);
        }
        return terms;
    }

    // A product as the terms it has when its one sum of lights is multiplied out.
    std::vector<ExpressionId> Distributed(std::vector<ExpressionId> factors)
    {
        const auto sum = std::ranges::find_if(factors, [&](ExpressionId f) {
            return all[f].op == ExpressionOp::Sum && Find(f, [](const Expression& e) {
                       return e.op == ExpressionOp::Name && e.data >> 2 == Name_Gleam;
                   }) != kNoExpression;
        });
        if (sum == factors.end())
            return {all.Product(factors)};
        const std::vector<ExpressionId> parts = all.Terms(*sum);
        factors.erase(sum);
        std::vector<ExpressionId> out;
        for (const ExpressionId part : parts)
            out.push_back(all.Product(all.Product(factors), part));
        return out;
    }

    std::vector<ChannelPart> Parts(ExpressionId colour, uint32_t channel)
    {
        std::vector<ExpressionId> terms = Apart(colour);
        Sort(terms, channel);
        std::vector<ChannelPart> parts;
        for (const ExpressionId term : terms)
        {
            ChannelPart part;
            double number = 1.0;
            std::vector<ExpressionId> rest;
            bool sun = false;
            bool gleam = false;
            for (const ExpressionId f : all.Factors(term, &number))
            {
                if (IsConstant(f, kTint, channel))
                    part.tinted = true;
                else if (IsConstant(f, kSunColour, channel) || IsName(f, Name_Visibility))
                    sun = true;
                else if (IsName(f, Name_Gleam))
                    gleam = true;
                else if (IsDiffuse(f, channel) && part.light == MaterialLight::None)
                    part.light = MaterialLight::Diffuse;
                else
                    rest.push_back(f);
            }
            if (gleam || sun)
                part.light = gleam ? MaterialLight::Highlight : MaterialLight::Sunlight;
            rest.push_back(all.Number(number));
            part.rest = all.Product(rest);
            parts.push_back(part);
        }
        return parts;
    }

    using ColourPart = std::array<ChannelPart, 3>;

    std::vector<ColourPart> ColourParts(const ExpressionId (&colour)[3])
    {
        const std::vector<ChannelPart> channels[3] = {Parts(colour[0], 0), Parts(colour[1], 1), Parts(colour[2], 2)};
        std::vector<ColourPart> parts;
        if (channels[0].size() != channels[1].size() || channels[0].size() != channels[2].size())
            Fail("channels with different parts");
        else
            for (size_t i = 0; i < channels[0].size(); ++i)
                parts.push_back({channels[0][i], channels[1][i], channels[2][i]});
        return parts;
    }

    // The same with a tint of 1.
    ExpressionId Untinted(ExpressionId id)
    {
        const Expression e = all[id];
        if (e.op == ExpressionOp::Constant && e.data >> 2 == kTint)
            return all.Number(1.0);
        if (e.op != ExpressionOp::Sum && e.op != ExpressionOp::Product)
            return id;
        std::vector<ExpressionId> parts = {all.Number(e.number)};
        for (size_t i = 0; i < e.parts.size(); ++i)
            parts.push_back(e.op == ExpressionOp::Sum ? all.Times(e.factors[i], Untinted(e.parts[i])) : Untinted(e.parts[i]));
        return e.op == ExpressionOp::Sum ? all.Sum(parts) : all.Product(parts);
    }

    void AddColour(const ColourPart& channels, MaterialTint tint)
    {
        MaterialPart part;
        part.light = channels[0].light;
        part.tint = tint;
        material.lit = material.lit || part.light != MaterialLight::None;
        const auto layers = Layers({channels[0].rest, channels[1].rest, channels[2].rest});
        if (!layers || channels[1].light != part.light || channels[2].light != part.light)
        {
            Fail("a colour that isn't layers: " + all.Text(channels[0].rest, 9));
            return;
        }
        part.layers = *layers;
        material.parts.push_back(part);
    }

    void Colour(const PixelResult& plain, const PixelResult& tinted)
    {
        ExpressionId colours[3];
        ExpressionId others[3]; // what there is only without the tint
        for (uint32_t i = 0; i < 3; ++i)
        {
            colours[i] = Rewrite(tinted.colour[i]);
            others[i] = all.Sum(Rewrite(plain.colour[i]), all.Times(-1.0, Untinted(colours[i])));
        }
        for (const ColourPart& part : ColourParts(colours))
            AddColour(part, part[0].tinted ? MaterialTint::Colours : MaterialTint::Nothing);
        if (std::ranges::all_of(others, [&](ExpressionId id) { return all.IsNumber(id, 0.0); }))
            return;
        for (const ColourPart& part : ColourParts(others))
            AddColour(part, MaterialTint::Removes);
    }

    // A third of each channel of a colour is added to it, for what shines to be seen on glass too.
    void Opacity(ExpressionId alpha, MaterialTint tint)
    {
        std::vector<ExpressionId> rest;
        std::vector<ExpressionId> thirds;
        for (const ExpressionId term : all.Terms(Rewrite(alpha)))
        {
            double number = 1.0;
            const std::vector<ExpressionId> factors = all.Factors(term, &number);
            if (factors.size() == 2 && number == 1.0 && std::ranges::all_of(factors, [&](ExpressionId f) {
                    return IsName(f, Name_Gleam) || IsName(f, Name_Visibility);
                }))
                material.gleams = true;
            else if (factors.size() == 1 && std::abs(number - 1.0 / 3.0) < 1e-4 && all[factors[0]].op == ExpressionOp::Saturate)
                thirds.push_back(all[factors[0]].parts[0]);
            else
                rest.push_back(term);
        }
        const ExpressionId whole = all.Sum(rest);
        const auto layers = Layers({whole, whole, whole});
        if (!layers || thirds.size() % 3)
        {
            Fail("an opacity that isn't layers: " + all.Text(Rewrite(alpha), 9));
            return;
        }
        material.parts.push_back({MaterialLight::Opacity, tint, *layers});
        while (!thirds.empty())
            Glow(thirds, tint);
    }

    void Drop(ExpressionId killed)
    {
        const ExpressionId test = Find(killed, [](const Expression& e) { return e.op == ExpressionOp::IsGreaterOrEqual; });
        if (test == kNoExpression)
        {
            Fail("a material that drops pixels: " + all.Text(killed));
            return;
        }
        const ExpressionId above = Rewrite(all.Sum(all[test].parts[0], all.Times(-1.0, all[test].parts[1])));
        const auto layers = Layers({above, above, above});
        if (layers)
            material.drop = *layers;
        else
            Fail("a material that drops pixels: " + all.Text(killed));
    }

    void Glow(std::vector<ExpressionId>& thirds, MaterialTint tint)
    {
        ExpressionId channels[3];
        for (uint32_t i = 0; i < 3; ++i)
        {
            const auto own = [&](ExpressionId id) { return std::ranges::count(Order(id, i), 'p'); };
            const auto best = std::ranges::max_element(thirds, {}, own);
            channels[i] = *best;
            thirds.erase(best);
        }
        const auto layers = Layers(channels);
        if (layers)
            material.parts.push_back({MaterialLight::Glow, tint, *layers});
        else
            Fail("a brightness that isn't layers: " + all.Text(channels[0], 9));
    }

    // ---- The normal: normalize(x * tangent + y * binormal + sqrt(abs(1 - x * x - y * y)) * normal).

    void Normal()
    {
        if (!hasNormal || !problem.empty())
            return;
        const uint32_t own = OwnNormal(normal);
        if (own != Material::kNoInput)
        {
            SetInput(&material.normal, own);
            return;
        }
        double number = 1.0;
        ExpressionId sum = kNoExpression;
        for (const ExpressionId f : all.Factors(normal[0], &number))
            if (all[f].op == ExpressionOp::Sum)
                sum = f;
        if (sum == kNoExpression || all[sum].parts.size() != 3)
        {
            Fail("a normal that isn't bumps: " + all.Text(normal[0], 6));
            return;
        }
        ExpressionId sides[3] = {kNoExpression, kNoExpression, kNoExpression};
        for (const ExpressionId term : all.Terms(sum))
        {
            std::vector<ExpressionId> factors = all.Factors(term, &number);
            const auto input = std::ranges::find_if(factors, [&](ExpressionId f)
                                                    { return all[f].op == ExpressionOp::Input; });
            if (input == factors.end() || (all[*input].data & 3) > 2)
            {
                Fail("a normal with an unusual frame: " + all.Text(normal[0], 6));
                return;
            }
            SetInput(&material.rows[0], all[*input].data >> 2);
            const uint32_t side = all[*input].data & 3;
            factors = Without(factors, *input);
            factors.push_back(all.Number(number));
            sides[side] = all.Product(factors);
        }
        for (uint32_t i = 1; i < 3; ++i)
            SetInput(&material.rows[i], RowOf(normal[i]));
        if (std::ranges::count(sides, kNoExpression) || all[sides[2]].op != ExpressionOp::SquareRoot)
            Fail("a normal without its height: " + all.Text(normal[0], 6));
        else
        {
            std::ranges::copy(sides, bumped.begin());
            Bumps(sides, sides[2]);
        }
    }

    // The interpolator with the row that a component of a bumped normal is the dot product with.
    uint32_t RowOf(ExpressionId component)
    {
        double number = 1.0;
        for (const ExpressionId sum : all.Factors(component, &number))
            if (all[sum].op == ExpressionOp::Sum)
                for (const ExpressionId f : all.Factors(all.Terms(sum)[0], &number))
                    if (all[f].op == ExpressionOp::Input)
                        return all[f].data >> 2;
        Fail("a normal without a row of its frame");
        return 0;
    }

    void Bumps(ExpressionId (&sides)[3], ExpressionId height)
    {
        // What the height was made of, which isn't all of it when there's a second bump map.
        ExpressionId squares[2] = {sides[0], sides[1]};
        const Expression root = all[height];
        const Expression under = all[root.parts[0]].op == ExpressionOp::Absolute ? all[all[root.parts[0]].parts[0]] : all[root.parts[0]];
        std::vector<ExpressionId> made;
        for (const ExpressionId part : under.parts)
        {
            double number = 1.0;
            const std::vector<ExpressionId> factors = all.Factors(part, &number);
            if (factors.size() == 2)
                made.push_back(factors[0]);
        }
        if (under.op != ExpressionOp::Sum || under.number != 1.0 || made.size() != 2)
        {
            Fail("a normal with another height: " + all.Text(height, 7));
            return;
        }
        const auto same = [&](ExpressionId a, ExpressionId b) { return a == b || a == all.Times(-1.0, b); };
        const auto usesFirst = [&](ExpressionId id)
        { return std::ranges::any_of(all[id].parts, [&](ExpressionId p) { return Order(Rewrite(p), 0).find(".p") != std::string::npos; }); };
        if (same(made[0], sides[1]) || same(made[1], sides[0]) || (!same(made[0], sides[0]) && !usesFirst(made[0])))
            std::swap(made[0], made[1]);
        ExpressionId extra[2] = {all.Number(0.0), all.Number(0.0)};
        if (!same(made[0], sides[0]) || !same(made[1], sides[1]))
        {
            for (uint32_t i = 0; i < 2; ++i)
            {
                const ExpressionId turned = all.Times(-1.0, made[i]);
                const ExpressionId ways[2] = {all.Sum(sides[i], turned), all.Sum(sides[i], made[i])};
                const bool first = all[ways[0]].parts.size() <= all[ways[1]].parts.size();
                squares[i] = first ? made[i] : turned;
                extra[i] = first ? ways[0] : ways[1];
            }
        }
        const auto layers = Layers({Rewrite(squares[0]), Rewrite(squares[1]), Rewrite(squares[1])});
        const auto slopes = Layers({Rewrite(extra[0]), Rewrite(extra[1]), Rewrite(extra[1])});
        if (!layers || !slopes)
        {
            Fail("bumps that aren't layers: " + all.Text(squares[0], 8) + " and " + all.Text(extra[0], 8));
            return;
        }
        material.bumps = *layers;
        if (extra[0] != all.Number(0.0))
            material.slopes = *slopes;
    }

    const ShaderCode& code;
    Material& material;
    Expressions all;
    Switches switches;
    std::string problem;
    std::array<ExpressionId, 3> normal = {};
    std::array<ExpressionId, 3> longNormal = {kNoExpression, kNoExpression, kNoExpression}; // before it was normalized
    std::array<ExpressionId, 3> bumped = {kNoExpression, kNoExpression, kNoExpression};     // in the texture's space
    std::array<ExpressionId, 3> unpaintedLongNormal = longNormal;
    std::array<ExpressionId, 3> unpaintedBumped = bumped;
    bool hasNormal = false;
    bool hasGloss = false;
    std::map<ExpressionId, ExpressionId> rewritten;
    std::map<std::pair<ExpressionId, uint32_t>, std::optional<Steps>> chains;
};

class Packer
{
public:
    explicit Packer(render::MaterialData* out_) : out(*out_) {}

    bool Run(const Material& m)
    {
        out = {};
        if (m.reads.size() > render::kMaterialReads || m.parts.size() > render::kMaterialParts ||
            m.literals.size() > render::kMaterialLiterals)
            return false;
        out.lit = m.lit;
        out.shadowed = m.shadowed;
        out.biases = m.biases;
        out.painted = m.painted;
        out.exposed = m.exposed;
        out.greys = m.greys;
        out.overlaid = m.overlaid;
        out.nearLit = m.nearLit;
        out.gleams = m.gleams;
        out.recolourMask = static_cast<uint8_t>(m.recolourMask);
        out.position = m.position;
        out.normal = m.normal;
        out.view = m.view;
        std::ranges::copy(m.rows, out.rows);
        out.roughnessPower = static_cast<float>(m.roughnessPower);
        MaterialLayer gloss;
        gloss.term = m.roughness;
        gloss.mask.offset = m.gloss;
        out.gloss = Add({gloss}).first;
        out.bumps = Add(m.bumps);
        out.slopes = Add(m.slopes);
        out.drop = Add(m.drop);
        for (const MaterialPart& part : m.parts)
            out.parts[out.partCount++] = {part.light, part.tint, Add(part.layers)};
        for (const auto& literal : m.literals)
            std::ranges::transform(literal, out.literals[out.literalCount++], [](double v) { return static_cast<float>(v); });
        for (const MaterialRead& read : m.reads)
            Add(read, &out.reads[out.readCount++]);
        out.layerCount = static_cast<uint8_t>(std::min<size_t>(layerCount, render::kMaterialLayers));
        return layerCount <= render::kMaterialLayers;
    }

private:
    static render::MaterialValueData Pack(const MaterialValue& v)
    {
        return {static_cast<float>(v.number), static_cast<float>(v.scale), {v.registers[0], v.registers[1]}, {v.swizzles[0], v.swizzles[1]}};
    }

    static render::MaterialTermData Pack(const MaterialTerm& t)
    {
        return {t.source, t.read, t.swizzle, t.saturated, Pack(t.scale), Pack(t.offset)};
    }

    render::MaterialRun Add(const MaterialLayers& layers)
    {
        const render::MaterialRun run = {static_cast<uint8_t>(layerCount), static_cast<uint8_t>(layers.size())};
        for (const MaterialLayer& layer : layers)
            if (layerCount++ < render::kMaterialLayers)
                out.layers[layerCount - 1] = {Pack(layer.term), Pack(layer.mask), layer.operation, layer.masked, {}};
        return run;
    }

    void Add(const MaterialRead& read, render::MaterialReadData* to)
    {
        to->constant = read.constant;
        to->kind = read.kind;
        to->input = read.input;
        to->components = read.components;
        to->saturated = read.saturated;
        to->flat = read.flat;
        to->leftover = read.leftover;
        to->paint = read.paint;
        to->axisDepth = read.axisDepth;
        std::ranges::copy(read.directions, to->directions);
        std::ranges::copy(read.directionInputs, to->directionInputs);
        to->axis = Add(read.axis);
        to->facingScale = static_cast<float>(read.facingScale);
        if (read.kind != MaterialReadKind::Parallax && read.kind != MaterialReadKind::Volume)
            return;
        MaterialLayer values;
        values.term = read.height;
        values.mask.scale = read.scale;
        values.mask.offset = read.offset;
        to->values = Add(MaterialLayers{values}).first;
    }

    render::MaterialData& out;
    size_t layerCount = 0;
};
} // namespace

bool PackMaterial(const Material& material, render::MaterialData* out)
{
    return Packer(out).Run(material);
}

bool DescribeMaterial(const ShaderCode& code, Material* material, std::string* why)
{
    *why = Describer(code, *material).Run();
    return why->empty();
}
} // namespace install
