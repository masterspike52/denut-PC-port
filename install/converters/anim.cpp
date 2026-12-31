#include <algorithm>
#include <array>
#include <cmath>
#include <optional>

#include "install/converters/converters.h"
#include "install/glb.h"

// An anim's JSON is its record (assets/types/anim_record.h), its key streams still packed. This decodes them as
// AnimClip's BITSTREAM codecs do (game/anim_clip.cpp) for the .glb beside it, which is only for viewing.
namespace install
{
namespace
{
using assets::Json;

constexpr uint32_t kNoBone = 0xFFFF;
constexpr uint32_t kBoneValues = 9;  // a rotation's x, y and z, a translation and a scale
constexpr uint32_t kPoseFloats = 12; // PoseBone
constexpr uint32_t kTranslationAt = 4;
constexpr uint32_t kScaleAt = 8;
constexpr uint32_t kFirstBoneNode = 2;     // after the root and the mesh
constexpr float kFrameSeconds = 1.0f / 30.0f;
constexpr uint32_t kShapeVertices = 6;
constexpr uint32_t kMaxVertices = 0xFFFF; // 16-bit indices

using Vec3 = std::array<float, 3>;
using Quat = std::array<float, 4>;

const Json* Member(const Json* record, std::string_view name)
{
    const Json* const value = record && record->GetKind() == Json::Kind::Object ? record->Find(name) : nullptr;
    return value && !value->IsNull() ? value : nullptr;
}

uint32_t Number(const Json* record, std::string_view name)
{
    const Json* const value = Member(record, name);
    uint64_t number = 0;
    return value && value->GetUnsigned(&number) ? static_cast<uint32_t>(number) : 0;
}

float Real(const Json* record, std::string_view name)
{
    const Json* const value = Member(record, name);
    float number = 0.0f;
    return value && value->GetFloat(&number) ? number : 0.0f;
}

// Null gives an empty list.
std::vector<uint32_t> Numbers(const Json* list)
{
    std::vector<uint32_t> out(list ? list->Count() : 0);
    for (size_t i = 0; i < out.size(); ++i)
    {
        int64_t number = 0;
        list->At(i).GetSigned(&number);
        out[i] = static_cast<uint32_t>(number);
    }
    return out;
}

std::vector<float> Reals(const Json* list)
{
    std::vector<float> out(list ? list->Count() : 0);
    for (size_t i = 0; i < out.size(); ++i)
        list->At(i).GetFloat(&out[i]);
    return out;
}

Json RealList(std::span<const float> values)
{
    Json list = Json::Array();
    for (const float value : values)
        list.Add(Json::Float(value));
    return list;
}

struct Bone
{
    std::string name;
    Vec3 offset;     // from its parent
    Vec3 position;   // in the model
    uint32_t parent; // kNoBone for none
    bool undoes;     // its matrix takes its parent's scale back out
};

struct Pose
{
    uint32_t keys = 0;
    std::vector<float> floats; // per key, per bone, a PoseBone

    const float* At(uint32_t key, size_t bone, size_t bones) const
    {
        return &floats[(key * bones + bone) * kPoseFloats];
    }
    float* At(uint32_t key, size_t bone, size_t bones) { return &floats[(key * bones + bone) * kPoseFloats]; }
};

// Past the end it reads zeros, as the game does in the record the loader builds.
uint32_t ReadBits(const std::vector<uint32_t>& words, size_t bit, uint32_t width)
{
    const size_t word = bit / 32;
    const uint64_t low = word < words.size() ? words[word] : 0;
    const uint64_t high = word + 1 < words.size() ? words[word + 1] : 0;
    const uint64_t pair = low | (high << 32);
    return static_cast<uint32_t>((pair >> (bit % 32)) & ((uint64_t{1} << width) - 1));
}

uint32_t KeyCount(uint32_t count, float rate)
{
    return static_cast<uint32_t>(std::ceil(static_cast<float>(count - 1) * rate + 1.0f));
}

bool ReadBones(const Json* anim, std::vector<Bone>* out, std::string* why)
{
    const Json* const skeleton = Member(anim, "skeleton");
    const Json* const bones = Member(skeleton, "bones");
    const Json* const names = Member(Member(skeleton, "boneProperties"), "properties");
    const std::vector<uint32_t> undoes = Numbers(Member(anim, "undoParentScaleBits"));
    if (!bones || !names || names->Count() != bones->Count() || bones->Count() != Number(anim, "boneCount") ||
        bones->Count() * kShapeVertices > kMaxVertices)
    {
        *why = "an anim without its skeleton";
        return false;
    }
    for (size_t i = 0; i < bones->Count(); ++i)
    {
        const Json* const record = &bones->At(i);
        const std::vector<float> offset = Reals(Member(record, "parentOffset"));
        const std::vector<float> position = Reals(Member(record, "position"));
        Bone bone;
        if (const Json* const name = Member(&names->At(i), "name"))
            bone.name = name->Text();
        std::copy_n(offset.begin(), 3, bone.offset.begin());
        std::copy_n(position.begin(), 3, bone.position.begin());
        bone.parent = Number(record, "parent");
        bone.undoes = bone.parent != kNoBone && i / 8 < undoes.size() && (undoes[i / 8] & (0x80u >> (i % 8))) != 0;
        if (bone.parent != kNoBone && bone.parent >= i)
        {
            *why = "an anim's bone comes before its parent";
            return false;
        }
        out->push_back(std::move(bone));
    }
    return true;
}

bool DecodePose(const Json* header, size_t bones, Pose* pose, std::string* why)
{
    const Json* const stream = Member(header, "bases");
    const std::vector<uint32_t> bases = Numbers(Member(stream, "bases"));
    const std::vector<uint32_t> words = Numbers(Member(stream, "keys"));
    const std::vector<uint32_t> widths = Numbers(Member(header, "widths"));
    const std::vector<float> scales = Reals(Member(header, "scales"));
    const std::vector<float> defaults = Reals(Member(header, "defaults"));
    const Json* const controls = Member(header, "controlBytes");
    const uint32_t keyBytes = Number(header, "bytesPerKey");
    const bool wide = Number(header, "isWide") != 0;
    pose->keys = Number(header, "keyCount");
    *why = "an anim's bones in another layout";
    if (Number(header, "valuesPerItem") != kBoneValues || Number(header, "cachedFloatsPerItem") != kPoseFloats ||
        Number(header, "itemCount") != bones || !controls || controls->Count() != bones ||
        scales.size() != kBoneValues || defaults.size() != kBoneValues || !pose->keys)
        return false;

    pose->floats.assign(size_t{pose->keys} * bones * kPoseFloats, 0.0f);
    size_t base = 0;
    size_t width = 0;
    size_t bit = 0;
    for (size_t bone = 0; bone < bones; ++bone)
    {
        // The rotation's control byte, then the translation's if its bit 1 is set and the scale's if bit 0 is.
        const Json& record = controls->At(bone);
        const uint32_t first = Number(&record, "control0");
        const uint32_t second = Number(&record, "control1");
        const uint32_t runs[3] = {first, first & 2 ? second : 0,
                                  (first & 3) == 3 ? Number(&record, "control2") : first & 1 ? second : 0};
        for (uint32_t value = 0; value < kBoneValues; ++value)
        {
            const uint32_t control = runs[value / 3];
            const bool present = (control & (0x80u >> (value % 3))) != 0;
            const bool constant = (control & (0x10u >> (value % 3))) != 0;
            const size_t slot = value + value / 3; // after the rotation's w and the translation's
            float number = 0.0f;
            uint32_t bits = 0;
            if (present)
            {
                if (base >= bases.size())
                    return false;
                number = static_cast<float>(static_cast<int32_t>(bases[base++]));
                if (!constant)
                {
                    // A byte each, or a nibble with the low one first.
                    if (width >= (wide ? widths.size() : widths.size() * 2))
                        return false;
                    const uint32_t stored = wide ? widths[width] : (widths[width / 2] >> (width % 2 * 4)) & 0xF;
                    if (stored >= 32)
                        return false;
                    bits = stored + 1;
                    ++width;
                }
            }
            for (uint32_t key = 0; key < pose->keys; ++key)
            {
                float result = defaults[value];
                if (present && constant)
                    result = scales[value] * number;
                else if (present)
                    result = (static_cast<float>(ReadBits(words, size_t{key} * keyBytes * 8 + bit, bits)) + number) *
                             scales[value];
                pose->At(key, bone, bones)[slot] = result;
            }
            bit += bits;
        }
        for (uint32_t key = 0; key < pose->keys; ++key)
        {
            float* const q = pose->At(key, bone, bones);
            q[3] = std::sqrt(std::max(1.0f - (q[2] * q[2] + (q[0] * q[0] + q[1] * q[1])), 0.0f));
        }
    }
    why->clear();
    return true;
}

// Makes them unit length, and each the nearer of its two forms to the one before.
void SmoothRotations(std::vector<float>* rotations)
{
    std::vector<float>& q = *rotations;
    for (size_t i = 0; i + 3 < q.size(); i += 4)
    {
        const float length = std::sqrt(q[i] * q[i] + q[i + 1] * q[i + 1] + q[i + 2] * q[i + 2] + q[i + 3] * q[i + 3]);
        float scale = length > 0.0f ? 1.0f / length : 0.0f;
        if (i && q[i] * q[i - 4] + q[i + 1] * q[i - 3] + q[i + 2] * q[i - 2] + q[i + 3] * q[i - 1] < 0.0f)
            scale = -scale;
        for (size_t j = 0; j < 4; ++j)
            q[i + j] *= scale;
        if (length == 0.0f)
            q[i + 3] = 1.0f;
    }
}

// Euler_ToQuaternion of order 0.
Quat RotationOfAngles(const Vec3& angles)
{
    const float si = std::sin(angles[0] * 0.5f);
    const float ci = std::cos(angles[0] * 0.5f);
    const float sj = std::sin(angles[1] * 0.5f);
    const float cj = std::cos(angles[1] * 0.5f);
    const float sk = std::sin(angles[2] * 0.5f);
    const float ck = std::cos(angles[2] * 0.5f);
    return {ck * si * cj - sk * ci * sj, sk * si * cj + ck * ci * sj, sk * ci * cj - ck * si * sj,
            sk * si * sj + ck * ci * cj};
}

struct Node
{
    std::string name;
    std::optional<Vec3> translation;
    std::vector<uint32_t> children;
};

class AnimGlb
{
public:
    AnimGlb(const Json* anim_, std::string name_, const std::vector<Bone>& bones_, const Pose& pose_)
        : anim(anim_), name(std::move(name_)), bones(bones_), pose(pose_)
    {
    }

    std::vector<uint8_t> Write()
    {
        nodes.push_back({name, std::nullopt, {}});
        nodes.push_back({"bones", std::nullopt, {}});
        for (const Bone& bone : bones)
            nodes.push_back({bone.name, bone.offset, {}});
        AddTimes();
        AddRootMotion();
        for (size_t i = 0; i < bones.size(); ++i)
            AddBone(i);

        Json document = Json::Object();
        Json asset = Json::Object();
        asset.Set("version", Json::String("2.0"));
        asset.Set("generator", Json::String("denut_install"));
        document.Set("asset", std::move(asset));
        document.Set("scene", Json::Unsigned(0));
        Json scene = Json::Object();
        Json& roots = scene.Set("nodes", Json::Array());
        roots.Add(Json::Unsigned(0));
        roots.Add(Json::Unsigned(1));
        document.Set("scenes", Json::Array()).Add(std::move(scene));
        document.Set("nodes", Nodes());
        document.Set("meshes", Json::Array()).Add(Mesh());
        document.Set("skins", Json::Array()).Add(Skin());
        if (channels.Count())
        {
            Json animation = Json::Object();
            animation.Set("name", Json::String(name));
            animation.Set("samplers", std::move(samplers));
            animation.Set("channels", std::move(channels));
            document.Set("animations", Json::Array()).Add(std::move(animation));
        }
        return glb.Finish(std::move(document));
    }

private:
    // A key is 1 / rate frames, and the last one is at the end. A few anims have no length that makes sense.
    void AddTimes()
    {
        const uint32_t count = Number(anim, "keyCount");
        const float rate = Real(anim, "keyRate");
        float frame = count > 1 ? Real(anim, "length") / static_cast<float>(count - 1) : 0.0f;
        if (!(frame > 0.0f && frame <= 1.0f))
            frame = kFrameSeconds;
        const auto step = static_cast<uint32_t>(1.0f / rate + 0.5f);
        std::vector<float> times(KeyCount(count, rate));
        for (size_t i = 0; i < times.size(); ++i)
            times[i] = static_cast<float>(std::min(static_cast<uint32_t>(i) * step, count - 1)) * frame;
        allTimes = glb.AddBounded(times, 1);
        const float start = 0.0f;
        firstTime = glb.AddBounded({&start, 1}, 1);
    }

    // Leaves out what never leaves its rest, and keeps one key of what never changes.
    void Animate(uint32_t node, std::string_view path, std::span<const float> values, std::span<const float> rest)
    {
        const size_t width = rest.size();
        bool still = true;
        for (size_t i = width; i < values.size() && still; ++i)
            still = values[i] == values[i - width];
        if (still && std::equal(rest.begin(), rest.end(), values.begin()))
            return;
        if (still)
            values = values.first(width);
        Json sampler = Json::Object();
        sampler.Set("input", Json::Unsigned(still ? firstTime : allTimes));
        sampler.Set("output", Json::Unsigned(glb.Add(values, static_cast<uint32_t>(width))));
        samplers.Add(std::move(sampler));
        Json target = Json::Object();
        target.Set("node", Json::Unsigned(node));
        target.Set("path", Json::String(path));
        Json channel = Json::Object();
        channel.Set("sampler", Json::Unsigned(samplers.Count() - 1));
        channel.Set("target", std::move(target));
        channels.Add(std::move(channel));
    }

    // AnimRootRecord's keys, on the node above the bones.
    void AddRootMotion()
    {
        const Json* const root = Member(anim, "rootRecord");
        const std::vector<float> data = Reals(Member(root, "keys"));
        if (data.empty())
            return;
        const bool moves[3] = {Number(root, "translationAnimated0") != 0, Number(root, "translationAnimated1") != 0,
                               Number(root, "translationAnimated2") != 0};
        const bool turns[3] = {Number(root, "rotationAnimated0") != 0, Number(root, "rotationAnimated1") != 0,
                               Number(root, "rotationAnimated2") != 0};
        const bool quaternion = Number(root, "usesQuaternion") != 0 && (turns[0] || turns[1] || turns[2]);
        const uint32_t keys = KeyCount(Number(anim, "keyCount"), Real(root, "keyRate"));
        std::vector<float> translations;
        std::vector<float> rotations;
        auto next = data.begin(); // the visitor has read as many as the flags say
        for (uint32_t key = 0; key < keys; ++key)
        {
            for (const bool move : moves)
                translations.push_back(move ? *next++ : 0.0f);
            Quat rotation;
            if (quaternion)
            {
                std::copy_n(next, 4, rotation.begin());
                next += 4;
            }
            else
            {
                Vec3 angles;
                for (size_t i = 0; i < 3; ++i)
                    angles[i] = turns[i] ? *next++ : 0.0f;
                rotation = RotationOfAngles(angles);
            }
            rotations.insert(rotations.end(), rotation.begin(), rotation.end());
        }
        SmoothRotations(&rotations);
        Animate(0, "translation", translations, kNoTranslation);
        Animate(0, "rotation", rotations, kNoRotation);
    }

    void AddBone(size_t index)
    {
        const Bone& bone = bones[index];
        const auto node = static_cast<uint32_t>(kFirstBoneNode + index);
        uint32_t top = node;
        if (pose.keys)
        {
            std::vector<float> translations;
            std::vector<float> rotations;
            std::vector<float> scales;
            std::vector<float> unscales;
            for (uint32_t key = 0; key < pose.keys; ++key)
            {
                const float* const own = pose.At(key, index, bones.size());
                rotations.insert(rotations.end(), own, own + 4);
                scales.insert(scales.end(), own + kScaleAt, own + kScaleAt + 3);
                for (size_t i = 0; i < 3; ++i)
                    translations.push_back(own[kTranslationAt + i] + bone.offset[i]);
                for (size_t i = 0; i < 3 && bone.undoes; ++i)
                {
                    const float scale = pose.At(key, bone.parent, bones.size())[kScaleAt + i];
                    unscales.push_back(scale != 0.0f ? 1.0f / scale : 1.0f);
                }
            }
            if (std::any_of(unscales.begin(), unscales.end(), [](float scale) { return scale != 1.0f; }))
            {
                // A node between the bone and its parent takes the parent's scale back out.
                top = static_cast<uint32_t>(nodes.size());
                nodes.push_back({bone.name + " unscaled", bone.offset, {node}});
                nodes[node].translation.reset();
                Animate(top, "scale", unscales, kNoScale);
            }
            SmoothRotations(&rotations);
            Animate(top, "translation", translations, bone.offset);
            Animate(node, "rotation", rotations, kNoRotation);
            Animate(node, "scale", scales, kNoScale);
        }
        nodes[bone.parent == kNoBone ? 0 : kFirstBoneNode + bone.parent].children.push_back(top);
    }

    Json Nodes() const
    {
        Json list = Json::Array();
        for (size_t i = 0; i < nodes.size(); ++i)
        {
            Json node = Json::Object();
            node.Set("name", Json::String(nodes[i].name));
            if (nodes[i].translation)
                node.Set("translation", RealList(*nodes[i].translation));
            if (i == 1)
            {
                node.Set("mesh", Json::Unsigned(0));
                node.Set("skin", Json::Unsigned(0));
            }
            if (!nodes[i].children.empty())
            {
                Json& children = node.Set("children", Json::Array());
                for (const uint32_t child : nodes[i].children)
                    children.Add(Json::Unsigned(child));
            }
            list.Add(std::move(node));
        }
        return list;
    }

    // A pointed shape from start to end that moves with a bone.
    void AddShape(const Vec3& start, const Vec3& end, float radius, size_t bone)
    {
        const Vec3 axis = {end[0] - start[0], end[1] - start[1], end[2] - start[2]};
        const float length = std::sqrt(axis[0] * axis[0] + axis[1] * axis[1] + axis[2] * axis[2]);
        size_t least = 0;
        for (size_t i = 1; i < 3; ++i)
        {
            if (std::fabs(axis[i]) < std::fabs(axis[least]))
                least = i;
        }
        Vec3 side = {};
        side[least] = 1.0f;
        Vec3 u = Cross(axis, side);
        const float scale = radius / std::sqrt(u[0] * u[0] + u[1] * u[1] + u[2] * u[2]);
        for (float& component : u)
            component *= scale;
        const Vec3 across = Cross(axis, u);

        const auto first = static_cast<uint16_t>(positions.size() / 3);
        const auto add = [&](float along, float byU, float byV) {
            for (size_t i = 0; i < 3; ++i)
                positions.push_back(start[i] + axis[i] * along + u[i] * byU + across[i] / length * byV);
            joints.insert(joints.end(), {static_cast<uint16_t>(bone), uint16_t{0}, uint16_t{0}, uint16_t{0}});
            weights.insert(weights.end(), {1.0f, 0.0f, 0.0f, 0.0f});
        };
        constexpr float kWidest = 0.15f;
        add(0.0f, 0.0f, 0.0f);
        add(kWidest, 1.0f, 0.0f);
        add(kWidest, 0.0f, 1.0f);
        add(kWidest, -1.0f, 0.0f);
        add(kWidest, 0.0f, -1.0f);
        add(1.0f, 0.0f, 0.0f);
        for (uint32_t i = 0; i < 4; ++i)
        {
            const uint32_t a = first + 1 + i;
            const uint32_t b = first + 1 + (i + 1) % 4;
            for (const uint32_t corner : {uint32_t{first}, b, a, uint32_t{first} + 5, a, b})
                indices.push_back(static_cast<uint16_t>(corner));
        }
    }

    static Vec3 Cross(const Vec3& a, const Vec3& b)
    {
        return {a[1] * b[2] - a[2] * b[1], a[2] * b[0] - a[0] * b[2], a[0] * b[1] - a[1] * b[0]};
    }

    // The skeleton drawn, since most viewers show nothing for bones alone.
    Json Mesh()
    {
        constexpr float kShortest = 1e-4f;
        constexpr float kThickness = 0.08f;
        for (size_t i = 0; i < bones.size(); ++i)
        {
            if (bones[i].parent == kNoBone)
                continue;
            const Vec3& start = bones[bones[i].parent].position;
            const Vec3& end = bones[i].position;
            const float length = std::hypot(end[0] - start[0], end[1] - start[1], end[2] - start[2]);
            if (length > kShortest)
                AddShape(start, end, length * kThickness, bones[i].parent);
        }
        if (positions.empty())
        {
            for (size_t i = 0; i < bones.size(); ++i)
            {
                const Vec3& start = bones[i].position;
                AddShape(start, {start[0], start[1] + 0.2f, start[2]}, 0.05f, i);
            }
        }

        Json attributes = Json::Object();
        attributes.Set("POSITION", Json::Unsigned(glb.AddBounded(positions, 3, GlbWriter::Target::Vertices)));
        attributes.Set("JOINTS_0", Json::Unsigned(glb.Add(joints, 4, GlbWriter::Target::Vertices)));
        attributes.Set("WEIGHTS_0", Json::Unsigned(glb.Add(weights, 4, GlbWriter::Target::Vertices)));
        Json primitive = Json::Object();
        primitive.Set("attributes", std::move(attributes));
        primitive.Set("indices", Json::Unsigned(glb.Add(indices, 1, GlbWriter::Target::Indices)));
        Json mesh = Json::Object();
        mesh.Set("name", Json::String("bones"));
        mesh.Set("primitives", Json::Array()).Add(std::move(primitive));
        return mesh;
    }

    Json Skin()
    {
        std::vector<float> matrices;
        Json list = Json::Array();
        for (size_t i = 0; i < bones.size(); ++i)
        {
            const Vec3& at = bones[i].position;
            matrices.insert(matrices.end(), {1.0f, 0.0f, 0.0f, 0.0f, 0.0f, 1.0f, 0.0f, 0.0f, 0.0f, 0.0f, 1.0f, 0.0f,
                                             -at[0], -at[1], -at[2], 1.0f});
            list.Add(Json::Unsigned(kFirstBoneNode + i));
        }
        Json skin = Json::Object();
        skin.Set("inverseBindMatrices", Json::Unsigned(glb.Add(matrices, 16)));
        skin.Set("skeleton", Json::Unsigned(0));
        skin.Set("joints", std::move(list));
        return skin;
    }

    static constexpr Vec3 kNoTranslation = {0.0f, 0.0f, 0.0f};
    static constexpr Quat kNoRotation = {0.0f, 0.0f, 0.0f, 1.0f};
    static constexpr Vec3 kNoScale = {1.0f, 1.0f, 1.0f};

    const Json* anim;
    std::string name;
    const std::vector<Bone>& bones;
    const Pose& pose;
    GlbWriter glb;
    std::vector<Node> nodes; // the root, the mesh, the bones, then those that take a scale out
    Json samplers = Json::Array();
    Json channels = Json::Array();
    uint32_t allTimes = 0;
    uint32_t firstTime = 0;
    std::vector<float> positions;
    std::vector<uint16_t> joints;
    std::vector<float> weights;
    std::vector<uint16_t> indices;
};
} // namespace

bool ConvertAnim(const SourceAsset& asset, std::vector<Output>* out, std::string* why)
{
    Json document;
    if (!RecordDocument(asset, &document, why))
        return false;
    const Json* const anim = document.Find("data");
    const float rate = Real(anim, "keyRate");
    const uint32_t count = Number(anim, "keyCount");
    if (!count || !(rate > 0.0f && rate <= 1.0f))
    {
        *why = "an anim without keys";
        return false;
    }
    std::vector<Bone> bones;
    if (!ReadBones(anim, &bones, why))
        return false;
    Pose pose;
    const Json* const header = Member(Member(anim, "boneBlock"), "header");
    if (header && !DecodePose(header, bones.size(), &pose, why))
        return false;
    if (pose.keys && pose.keys != KeyCount(count, rate))
    {
        *why = "an anim whose keys aren't as many as its rate says";
        return false;
    }
    std::vector<uint8_t> glb = AnimGlb(anim, document.Find("asset")->Text(), bones, pose).Write();
    out->push_back({".json", TextBytes(document.Dump())});
    out->push_back({".glb", std::move(glb)});
    return true;
}
} // namespace install
