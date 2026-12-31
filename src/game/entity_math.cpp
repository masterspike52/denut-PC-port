#include "game/entity_math.h"

#include <cfloat>
#include <cmath>
#include <cstdlib>
#include <cstring>

#include "core/array.h"
#include "core/bit_stream.h"
#include "core/caff.h"
#include "core/frame_timer.h"
#include "core/inline_array.h"
#include "core/string_util.h"
#include "core/vector_constants.h"
#include "game/anim_layers.h"
#include "game/asset_handlers.h"
#include "game/avatars_fx.h"
#include "game/camera.h"
#include "game/entity.h"
#include "game/level_script.h"
#include "game/level_shapes.h"
#include "game/model_instance.h"
#include "game/model_textures.h"
#include "game/multiplayer.h"
#include "game/object_grid.h"
#include "game/objects.h"
#include "game/profiles.h"
#include "game/replay_recorder.h"
#include "game/script_conditions.h"
#include "game/worlds.h"
#include "libraries/havok.h"

const Matrix44 g_identityMatrix{{{1.0f, 0.0f, 0.0f, 0.0f}, // 0x82E1BC10
                               {0.0f, 1.0f, 0.0f, 0.0f},
                               {0.0f, 0.0f, 1.0f, 0.0f},
                               {0.0f, 0.0f, 0.0f, 1.0f}}};

namespace
{
template <class T>
T* CaffAt(uint32_t address)
{
    return reinterpret_cast<T*>(Caff_Pointer(address));
}

// The asin polynomial in x squared, shared by Math_Asin's three ranges.
float AsinPolynomial(float x2)
{
    return (((x2 * 0x1.B38702p-5f + 0x1.3923DEp-5f) * x2 + 0x1.3640B4p-4f) * x2 + 0x1.55433Ep-3f) * x2 +
           0x1.000008p+0f;
}

// The atan polynomial in t squared, times t.
float AtanPolynomial(float t)
{
    const float t2 = t * t;
    const float p = (((((t2 * 0x1.B45B90p-8f - 0x1.0F32BEp-5f) * t2 + 0x1.439554p-4f) * t2 - 0x1.0E4088p-3f) * t2 +
                      0x1.9570BAp-3f) * t2 - 0x1.5527E6p-2f) * t2 + 0x1.FFFF6Ep-1f;
    return p * t;
}

constexpr float kHalfPi = 0x1.921FB6p+0f;
constexpr float kPi = 0x1.921FB6p+1f;

Vec4 Add(const Vec4& a, const Vec4& b)
{
    return Vec4{a.x + b.x, a.y + b.y, a.z + b.z, a.w + b.w};
}

Vec4 Scale(const Vec4& v, float s)
{
    return Vec4{v.x * s, v.y * s, v.z * s, v.w * s};
}

// The point's x, y and z through the matrix's rows, row 3 added whole.
Vec4 TransformPoint(float x, float y, float z, const Matrix44& m)
{
    return Add(Add(Scale(m.r[0], x), Scale(m.r[1], y)), Add(Scale(m.r[2], z), m.r[3]));
}

Matrix44 Multiply(const Matrix44& a, const Matrix44& b)
{
    Matrix44 out;
    for (int i = 0; i < 4; ++i)
    {
        const Vec4& row = a.r[i];
        out.r[i] = Add(Add(Scale(b.r[0], row.x), Scale(b.r[1], row.y)), Add(Scale(b.r[2], row.z), Scale(b.r[3], row.w)));
    }
    return out;
}

const EntityBones* EntityBoneSlot(const Entity* entity)
{
    return entity->world && entity->model
               ? static_cast<const EntityBones*>(
                     reinterpret_cast<const ModelInstance*>(entity->model)->boneSlots[entity->world->frameIndex])
               : nullptr;
}

// The Xbox reads a missing bone's position from address 0x0C.
const SkeletonBone* RequireBone(const SkeletonBone* bone)
{
    if (!bone)
        std::abort();
    return bone;
}

constexpr int kModelBoneSlotsSlot = 6;    // per bone, its skeleton slot or 0xFF for none
constexpr int kModelNodesSlot = 9;        // a count, then nodes of kModelNodeStride bytes starting with a 16-bit id
constexpr int kModelSpheresSlot = 10; // a count, a word, then entries that give their own size in byte 1
constexpr size_t kModelNodeStride = 0x44;

const ModelChunks* ChunksOf(const ModelAsset* model)
{
    return reinterpret_cast<const ModelChunks*>(Caff_Pointer(model->parts));
}

// A chunk of the model an entity's model leads to, or null.
const uint8_t* EntityModelChunk(const Entity* entity, int slot)
{
    const auto* model = entity->model ? static_cast<const ModelAsset*>(entity->model[0]) : nullptr;
    if (!model || !model->parts)
        return nullptr;
    return static_cast<const uint8_t*>(ChunksOf(model)->chunks[slot]);
}

// The render graph the model's graph chunk starts with the address of.
const RenderGraph* GraphOfModel(const void* model)
{
    const void* const chunk = ChunksOf(static_cast<const ModelAsset*>(model))->chunks[kModelRenderGraphSlot];
    return reinterpret_cast<const RenderGraph*>(Caff_Pointer(*static_cast<const uint32_t*>(chunk)));
}

uint16_t ReadU16(const uint8_t* p)
{
    uint16_t value;
    std::memcpy(&value, p, sizeof(value));
    return value;
}

int32_t ReadS32(const uint8_t* p)
{
    int32_t value;
    std::memcpy(&value, p, sizeof(value));
    return value;
}

// The next of the model's kind entries: byte 1 is an entry's size, and a size of 0 ends the walk.
const uint8_t* NextModelSphere(const uint8_t* entry)
{
    const uint8_t size = entry[1];
    return size ? entry + size : nullptr;
}

// Whether an entry is of one of the kinds, has a bone and isn't switched off.
bool ModelSphereMatches(const uint8_t* entry, uint32_t kinds)
{
    const uint32_t shift = ReadU16(entry + 2) & 63; // slw: shifts of 32 and over give 0
    const uint32_t bit = shift < 32 ? 1u << shift : 0;
    return (bit & kinds) && ReadU16(entry + 8) != 0xFFFF && !entry[0];
}
} // namespace

// 0x82369908. A polynomial asin, clamped to plus or minus pi/2 outside -1 to 1.
float Math_Asin(float x)
{
    if (x >= 1.0f)
        return kHalfPi;
    if (x <= -1.0f)
        return -kHalfPi;

    if (x * x <= 0.25f)
        return AsinPolynomial(x * x) * x;
    if (x > 0.5f)
    {
        const float h = 0.5f - x * 0.5f;
        return kHalfPi - std::sqrt(h) * AsinPolynomial(h) * 2.0f;
    }
    const float h = (x + 1.0f) * 0.5f;
    return std::sqrt(h) * AsinPolynomial(h) * 2.0f - kHalfPi;
}

// 0x8221B710
float Math_Fabs(float x)
{
    return std::fabs(x);
}

// 0x8220A6A0
float Math_Sqrt(float x)
{
    return std::sqrt(x);
}

// 0x821D37B0
float Math_InverseSqrt(float x)
{
    return 1.0f / Math_Sqrt(x);
}

// 0x82203720
bool Float_IsNearZero(float x)
{
    return Math_Fabs(x) < 1e-5f;
}

// 0x8223A310
bool Float_NearlyEqual(float a, float b, float epsilon)
{
    return std::fabs(a - b) <= epsilon;
}

// 0x82236A08
void Vector3_Scale(const float* v, float* out, float scale)
{
    out[0] = v[0] * scale;
    out[1] = v[1] * scale;
    out[2] = v[2] * scale;
}

// 0x821DE5A8. Math_Asin's polynomial, around pi/2.
float Math_Acos(float x)
{
    if (x > 1.0f)
        return 0.0f;
    if (x < -1.0f)
        return kPi;

    if (x * x <= 0.25f)
        return kHalfPi - AsinPolynomial(x * x) * x;
    if (x > 0.5f)
    {
        const float h = 0.5f - x * 0.5f;
        return std::sqrt(h) * AsinPolynomial(h) * 2.0f;
    }
    const float h = (x + 1.0f) * 0.5f;
    return kPi - std::sqrt(h) * AsinPolynomial(h) * 2.0f;
}

// 0x821DE4C8. Near the identity the axis is (1, 0, 0) and the angle 0.
float Quaternion_ToAxisAngle(const Vec4* q, float* axis)
{
    if (Math_Fabs(q->w) >= 0.99999f)
    {
        axis[1] = 0.0f;
        axis[2] = 0.0f;
        axis[0] = 1.0f;
        return 0.0f;
    }
    const float scale = Math_InverseSqrt(q->x * q->x + q->y * q->y + q->z * q->z);
    axis[0] = q->x * scale;
    axis[1] = scale * q->y;
    axis[2] = scale * q->z;
    float angle = Math_Acos(q->w) * 2.0f;
    if (angle > kPi)
        angle -= 2.0f * kPi;
    return angle;
}

// 0x82218288. A polynomial atan2; 0 for (0, 0).
float Math_Atan2(float y, float x)
{
    if (y == 0.0f && x == 0.0f)
        return 0.0f;

    const float ay = std::fabs(y);
    const float ax = std::fabs(x);
    const float r = ax > ay ? AtanPolynomial(ay / ax) : kHalfPi - AtanPolynomial(ax / ay);
    if (x < 0.0f)
        return y < 0.0f ? r - kPi : kPi - r;
    return y < 0.0f ? -r : r;
}

// 0x8221D898. The colour's bytes from the top down as four floats over 255.
void Color_UnpackArgb(uint32_t color, float* out)
{
    constexpr float kByteScale = 1.0f / 255.0f;
    out[0] = static_cast<float>(color >> 24) * kByteScale;
    out[1] = static_cast<float>((color >> 16) & 0xFF) * kByteScale;
    out[2] = static_cast<float>((color >> 8) & 0xFF) * kByteScale;
    out[3] = static_cast<float>(color & 0xFF) * kByteScale;
}

// 0x8222D9F0. Maps x from x0..x1 onto y0..y1 and clamps; a zero-width range gives y1.
float Math_Remap(float x, float x0, float x1, float y0, float y1)
{
    if (x1 == x0)
        return y1;
    const float result = (x - x0) / (x1 - x0) * (y1 - y0) + y0;
    if (y1 > y0)
    {
        if (!(result <= y1))
            return y1;
        return result >= y0 ? result : y0;
    }
    if (result < y1)
        return y1;
    return result > y0 ? y0 : result;
}

// 0x822646B8. Whether b - a, brought to [-pi, pi] by whole turns, is within tolerance of 0.
bool Math_AngleDiffWithin(float a, float b, float tolerance)
{
    constexpr float kInvTwoPi = 0.15915494f;             // flt_82109928
    constexpr double kTwoPiDouble = 6.2831854820251465; // dbl_82109930
    const float turns = (b - a) * kInvTwoPi;
    const float whole = static_cast<float>(std::nearbyint(static_cast<double>(turns)));
    const float diff = static_cast<float>((static_cast<double>(turns) - whole) * kTwoPiDouble);
    return !(diff < -tolerance) && diff <= tolerance;
}

// 0x82368BC0. Whether all three angles are within 0.001 of zero.
bool EulerAngles_IsZero(const float* angles)
{
    constexpr float kTolerance = 0.001f; // flt_820FEFEC
    return Math_AngleDiffWithin(angles[0], 0.0f, kTolerance) && Math_AngleDiffWithin(angles[1], 0.0f, kTolerance) &&
           Math_AngleDiffWithin(angles[2], 0.0f, kTolerance);
}

// 0x823665E0. Turns the angle toward the target by speed times time, at most pi; the result is wrapped to 0..2pi.
float Angle_StepToward(float angle, float target, float speed, float time)
{
    constexpr float kInvTwoPi = 0.15915494f;             // flt_82109928
    constexpr float kPi = 3.14159274f;                   // flt_82109804
    constexpr double kTwoPiDouble = 6.2831854820251465; // dbl_82109930
    constexpr double kAlmostHalf = 0.49999999;          // dbl_82109918
    const float step = speed * time;
    const float turns = (target - angle) * kInvTwoPi;
    const float whole = static_cast<float>(std::nearbyint(static_cast<double>(turns)));
    const float diff = static_cast<float>((static_cast<double>(turns) - whole) * kTwoPiDouble);
    const float maxStep = step - kPi >= 0.0f ? kPi : step;
    const float sign = diff >= 0.0f ? 1.0f : -1.0f;
    const float moved = sign * maxStep + angle;
    const float result = maxStep - sign * diff >= 0.0f ? target : moved;
    const float resultTurns = result * kInvTwoPi;
    const float below = static_cast<float>(std::nearbyint(static_cast<double>(resultTurns) - kAlmostHalf));
    return static_cast<float>((static_cast<double>(resultTurns) - below) * kTwoPiDouble);
}

// 0x82368A98. Each angle of a less b's, brought to [-pi, pi] by whole turns.
float* EulerAngles_Difference(float* out, const float* a, const float* b)
{
    constexpr float kInvTwoPi = 0.15915494f;
    constexpr double kTwoPiDouble = 6.2831854820251465;
    for (int i = 0; i < 3; ++i)
    {
        const float turns = (a[i] - b[i]) * kInvTwoPi;
        const float whole = static_cast<float>(std::nearbyint(static_cast<double>(turns)));
        out[i] = static_cast<float>((static_cast<double>(turns) - whole) * kTwoPiDouble);
    }
    return out;
}

// 0x82368C30. Whether the two sets of angles make the same rotation: their normalised quaternions match, or one
// matches the other negated, to within 0.000001.
bool EulerAngles_AreSameRotation(const float* a, const float* b)
{
    constexpr float kTolerance = 0.000001f;
    const Vec4 first = Quat_Normalize(Quat_FromEuler(a));
    const Vec4 second = Quat_Normalize(Quat_FromEuler(b));
    const auto near = [](float value, float to) { return !(value < to - kTolerance) && !(value > to + kTolerance); };
    if (near(first.x, second.x) && near(first.y, second.y) && near(first.z, second.z) && near(first.w, second.w))
        return true;
    return near(first.x, -second.x) && near(first.y, -second.y) && near(first.z, -second.z) &&
           near(first.w, -second.w);
}

// 0x82366970. Interpolates count {x, y} keys; outside them it runs between the last and first, a unit apart with wrap.
float Curve_Evaluate(float x, const float* keys, int32_t count, bool wrap)
{
    const int32_t last = count - 1;
    if (x < keys[0])
    {
        const float* key = &keys[2 * last];
        return Math_Remap(x, wrap ? key[0] - 1.0f : key[0], keys[0], key[1], keys[1]);
    }
    if (x > keys[2 * last])
    {
        const float* key = &keys[2 * last];
        return Math_Remap(x, key[0], wrap ? keys[0] + 1.0f : keys[0], key[1], keys[1]);
    }

    int32_t low = 0;
    int32_t high = last;
    if (high > 1)
    {
        do
        {
            const int32_t mid = low + (high - low) / 2;
            if (keys[2 * mid] > x)
                high = mid;
            else
                low = mid;
        } while (low + 1 < high);
    }
    return Math_Remap(x, keys[2 * low], keys[2 * high], keys[2 * low + 1], keys[2 * high + 1]);
}

// 0x82369730. The four keys around t (0..1 over the keys); returns how far t is past the current one.
float CatmullRom_GetKeyIndices(uint32_t count, float t, uint16_t* prev, uint16_t* cur, uint16_t* next,
                               uint16_t* next2, bool wrap)
{
    float x;
    if (wrap)
    {
        x = static_cast<float>(count) * t;
        const uint16_t c = static_cast<uint16_t>(static_cast<uint16_t>(static_cast<int64_t>(x)) % count);
        *cur = c;
        *prev = static_cast<uint16_t>((c + count - 1) % count);
        *next = static_cast<uint16_t>((c + 1) % count);
        *next2 = static_cast<uint16_t>((c + 2) % count);
    }
    else
    {
        const uint32_t last = count - 1;
        x = static_cast<float>(last) * t;
        const uint16_t c = static_cast<uint16_t>(static_cast<int64_t>(x));
        *cur = c;
        *prev = static_cast<uint16_t>(c - (c != 0));
        *next = static_cast<uint16_t>(c + (c != last));
        *next2 = static_cast<uint16_t>(*next + (*next != last));
    }
    return x - static_cast<float>(*cur);
}

// 0x82369850. The Xbox version takes an unused argument after count.
float CatmullRom_SampleFloatArray(uint32_t count, const float* keys, bool wrap, float t)
{
    uint16_t prev, cur, next, next2;
    const float f = CatmullRom_GetKeyIndices(count, t, &prev, &cur, &next, &next2, wrap);
    const float p0 = keys[prev];
    const float p1 = keys[cur];
    const float p2 = keys[next];
    const float p3 = keys[next2];
    const float a = ((p3 - p0) - (p2 - p1)) * 0.5f - (p2 - p1);
    const float b = ((p2 - p1) * 2.0f + p0) - (p1 + p3) * 0.5f;
    const float c = (p2 - p0) * 0.5f;
    return ((a * f + b) * f + c) * f + p1;
}

// 0x8221C6A8. Angles of a direction; false, with a 0 angle, when a component pair is within 2e-7 of zero.
bool Vector3_ToPitchYaw(float* pitch, float* yaw, const Vec4& v)
{
    constexpr float kEpsilon = 0x1.AD7F2Ap-23f; // flt_82109B24
    bool result = true;
    float horizontal = 0.0f;
    if (std::fabs(v.x) <= kEpsilon && std::fabs(v.z) <= kEpsilon)
    {
        *yaw = 0.0f;
        result = false;
    }
    else
    {
        horizontal = std::sqrt(v.z * v.z + v.x * v.x);
        *yaw = Math_Atan2(v.x, v.z);
    }

    if (std::fabs(v.y) <= kEpsilon && std::fabs(horizontal) <= kEpsilon)
    {
        *pitch = 0.0f;
        result = false;
    }
    else
    {
        *pitch = Math_Atan2(-v.y, horizontal);
    }
    return result;
}

// 0x821E0420. Where the segment from point along delta crosses the plane dot(normal, p) = offset, as a fraction of
// delta; false when the point is behind the plane or the segment stops short of it.
bool Plane_IntersectSegment(const Vec4* normal, float offset, const Vec4* point, const Vec4* delta, float* t)
{
    const float height = point->x * normal->x + point->y * normal->y + point->z * normal->z - offset;
    if (!(height >= 0.0f))
        return false;
    const float closing = -(delta->x * normal->x + delta->y * normal->y + delta->z * normal->z);
    if (closing < height)
        return false;
    *t = closing == 0.0f ? 0.0f : height / closing;
    return true;
}

// 0x8222D8E0. A direction's yaw; false, with 0, when x and z are within 2e-7 of zero.
bool Vector3_ToYaw(float* yaw, const Vec4& v)
{
    constexpr float kEpsilon = 0x1.AD7F2Ap-23f; // flt_82109B24
    if (std::fabs(v.x) <= kEpsilon && std::fabs(v.z) <= kEpsilon)
    {
        *yaw = 0.0f;
        return false;
    }
    *yaw = Math_Atan2(v.x, v.z);
    return true;
}

// 0x822037C0. A direction's pitch; false, with 0, when it is within 2e-7 of zero.
bool Vector3_PitchAngle(float* pitch, const Vec4& v)
{
    constexpr float kEpsilon = 0x1.AD7F2Ap-23f; // flt_82109B24
    const float horizontal = std::sqrt(v.z * v.z + v.x * v.x);
    if (std::fabs(v.y) <= kEpsilon && std::fabs(horizontal) <= kEpsilon)
    {
        *pitch = 0.0f;
        return false;
    }
    *pitch = Math_Atan2(-v.y, horizontal);
    return true;
}

// 0x821E80D0. Rows 0-2 of the rotation; row 3 is (0, 0, 0, 1).
void Quaternion_ToMatrix(const Vec4* q, Matrix44* out)
{
    const float x2 = q->x * 2.0f;
    const float y2 = q->y * 2.0f;
    const float z2 = q->z * 2.0f;
    const float zz = q->z * z2;
    const float yz = q->y * z2;
    out->r[0] = Vec4{1.0f - (zz + q->y * y2), q->x * y2 + q->w * z2, q->x * z2 - q->w * y2, 0.0f};
    out->r[1] = Vec4{q->x * y2 - q->w * z2, 1.0f - (zz + q->x * x2), yz + q->w * x2, 0.0f};
    out->r[2] = Vec4{q->x * z2 + q->w * y2, yz - q->w * x2, 1.0f - (q->y * y2 + q->x * x2), 0.0f};
    out->r[3] = Vec4{0.0f, 0.0f, 0.0f, 1.0f};
}

// 0x82208F90. The order's low 3 bits pick the axes, 8 a repeated first axis, 4 negates the angles and 16
// swaps the first and third.
void Euler_FromMatrix(const Matrix44* matrix, uint32_t order, float* a, float* b, float* c)
{
    static constexpr uint8_t kAxes[8][3] = {{0, 1, 2}, {1, 2, 0}, {2, 0, 1}, {0, 0, 0},
                                            {0, 2, 1}, {1, 0, 2}, {2, 1, 0}, {0, 0, 0}};
    const float* const m = &matrix->r[0].x;
    const auto at = [m](uint32_t row, uint32_t column) { return m[row * 4 + column]; };
    const uint32_t i = kAxes[order & 7][0];
    const uint32_t j = kAxes[order & 7][1];
    const uint32_t k = kAxes[order & 7][2];
    constexpr float kEpsilon = 1e-5f; // 0x82062FB0
    if (order & 8)
    {
        const float s = std::sqrt(at(k, i) * at(k, i) + at(j, i) * at(j, i)); // Math_Sqrt
        if (s > kEpsilon)
        {
            *a = Math_Atan2(at(j, i), at(k, i));
            *b = Math_Atan2(s, at(i, i));
            *c = Math_Atan2(at(i, j), -at(i, k));
        }
        else
        {
            *a = Math_Atan2(-at(k, j), at(j, j));
            *b = Math_Atan2(s, at(i, i));
            *c = 0.0f;
        }
    }
    else
    {
        const float s = std::sqrt(at(i, j) * at(i, j) + at(i, i) * at(i, i)); // Math_Sqrt
        if (s > kEpsilon)
        {
            *a = Math_Atan2(at(j, k), at(k, k));
            *b = Math_Atan2(-at(i, k), s);
            *c = Math_Atan2(at(i, j), at(i, i));
        }
        else
        {
            *a = Math_Atan2(-at(k, j), at(j, j));
            *b = Math_Atan2(-at(i, k), s);
            *c = 0.0f;
        }
    }
    if (order & 4)
    {
        *a = -*a;
        *b = -*b;
        *c = -*c;
    }
    if (order & 0x10)
    {
        const float first = *a;
        *a = *c;
        *c = first;
    }
}

// 0x82200460
void Euler_FromQuaternion(const Vec4* q, uint32_t order, float* a, float* b, float* c)
{
    Matrix44 matrix;
    Quaternion_ToMatrix(q, &matrix);
    Euler_FromMatrix(&matrix, order, a, b, c);
}

// 0x82218390. The angles of rows 0-2 once each is normalised; a zero row is left as it is.
void Euler_FromMatrixNormalized(float* out, const Matrix44& matrix)
{
    Matrix44 m = matrix;
    for (int i = 0; i < 3; ++i)
    {
        Vec4& row = m.r[i];
        const float lengthSq = row.x * row.x + row.y * row.y + row.z * row.z;
        const float scale = lengthSq == 0.0f ? 1.0f : 1.0f / std::sqrt(lengthSq);
        row.x *= scale;
        row.y *= scale;
        row.z *= scale;
    }

    out[0] = Math_Asin(-m.r[2].y);
    if (m.r[2].x != 0.0f || m.r[2].z != 0.0f)
        out[1] = Math_Atan2(m.r[2].x, m.r[2].z);
    else if (m.r[1].x != 0.0f || m.r[1].z != 0.0f)
        out[1] = Math_Atan2(m.r[1].x, m.r[1].z);
    else
        out[1] = 0.0f;
    out[2] = m.r[0].y == 0.0f && m.r[1].y == 0.0f ? 0.0f : Math_Atan2(m.r[0].y, m.r[1].y);
}

// 0x823695B8. Euler_FromMatrixNormalized with the matrix by value; the Xbox scales the rows by a reciprocal square
// root estimate rather than a full one.
float* Euler_FromMatrixByValue(float* out, Matrix44 matrix)
{
    Euler_FromMatrixNormalized(out, matrix);
    return out;
}

// 0x82217FD0. The entity's angles from its rotation, plus its parent frame's when it has a parent.
void Entity_GetWorldAngles(Entity* entity, float* out)
{
    float base[3] = {0.0f, 0.0f, 0.0f};
    if (Entity_GetParentKind(entity))
        Euler_FromMatrixNormalized(base, entity->attachment->parentFrame);

    const Vec4 q = entity->rotation;
    const float x2 = q.x * 2.0f;
    const float y2 = q.y * 2.0f;
    const float z2 = q.z * 2.0f;
    const float xx = q.x * x2;
    const float yy = q.y * y2;
    const float zz = q.z * z2;
    const float sinPitch = z2 * q.y - q.w * x2;
    const float rollY = q.w * y2 + q.x * z2;
    const float rollX = 1.0f - (yy + xx);
    const float length = std::sqrt(rollX * rollX + rollY * rollY);
    float yaw;
    float roll;
    if (length > 1e-6f)
    {
        yaw = Math_Atan2(y2 * q.x + q.w * z2, 1.0f - (zz + xx));
        roll = Math_Atan2(rollY, rollX);
    }
    else
    {
        yaw = Math_Atan2(-(y2 * q.x - q.w * z2), 1.0f - (zz + yy));
        roll = 0.0f;
    }
    const float pitch = Math_Atan2(-sinPitch, length);
    out[0] = base[0] + pitch;
    out[1] = base[1] + roll;
    out[2] = base[2] + yaw;
}

// 0x82211A40. A bone's matrix, or the identity when the slot has no bones.
void EntityBones_GetMatrix(Matrix44* out, const EntityBones* bones, int32_t index)
{
    if (bones->hasNoBones)
    {
        *out = g_identityMatrix;
        return;
    }
    const Matrix44& m = bones->matrices[index];
    *out = Matrix44{{{m.r[0].x, m.r[1].x, m.r[2].x, m.r[3].x},
                     {m.r[0].y, m.r[1].y, m.r[2].y, m.r[3].y},
                     {m.r[0].z, m.r[1].z, m.r[2].z, m.r[3].z},
                     {m.r[0].w, m.r[1].w, m.r[2].w, m.r[3].w}}};
}

// 0x82217308. Sets the bone's matrix, stored transposed, unless the slot has no bones.
void EntityBones_SetMatrix(EntityBones* bones, int32_t index, const Matrix44& m)
{
    if (bones->hasNoBones)
        return;
    bones->matrices[index] = Matrix44{{{m.r[0].x, m.r[1].x, m.r[2].x, m.r[3].x},
                                    {m.r[0].y, m.r[1].y, m.r[2].y, m.r[3].y},
                                    {m.r[0].z, m.r[1].z, m.r[2].z, m.r[3].z},
                                    {m.r[0].w, m.r[1].w, m.r[2].w, m.r[3].w}}};
}

// 0x8222B7B8
int32_t RenderGraph_GetBoneCount(const RenderGraph* graph)
{
    const auto* const skeleton = reinterpret_cast<const Skeleton*>(Caff_Pointer(graph->skeleton));
    return skeleton ? Skeleton_GetBoneCount(skeleton) : 0;
}

// 0x82210520. Turns angle the short way to target by gain times the gap, held between minStep and maxStep, per
// second and never past it; the result is wrapped to 0 to 2 pi.
float Angle_EaseToward(float angle, float target, float minStep, float maxStep, float gain, float frameTime)
{
    constexpr double kTwoPi = 6.2831854820251465; // dbl_82109930
    constexpr double kAlmostHalf = 0.49999999;    // dbl_82109918
    constexpr float kInverseTwoPi = 0.15915494f;  // flt_82109928
    const float turns = (target - angle) * kInverseTwoPi;
    const float nearest = static_cast<float>(std::nearbyint(static_cast<double>(turns)));
    const float gap = static_cast<float>((static_cast<double>(turns) - nearest) * kTwoPi);
    const float scaled = gap * gain;
    const float sign = scaled >= 0.0f ? 1.0f : -1.0f;
    const float distance = sign * gap;
    float step = sign * scaled;
    step = step - minStep >= 0.0f ? step : minStep;
    step = step - maxStep >= 0.0f ? maxStep : step;
    step *= frameTime;
    step = step - distance >= 0.0f ? distance : step;
    const float result = (step * sign + angle) * kInverseTwoPi;
    const double whole = std::nearbyint(static_cast<double>(result) - kAlmostHalf);
    return static_cast<float>((static_cast<double>(result) - static_cast<float>(whole)) * kTwoPi);
}

// 0x82210708. The bone count of the render graph instance[0] leads to, or 0 without a skeleton.
int32_t ModelInstance_GetBoneCount(void** instance)
{
    const RenderGraph* const graph = GraphOfModel(instance[0]);
    if (!RenderGraph_HasSkeleton(graph))
        return 0;
    return RenderGraph_GetBoneCount(graph);
}

// 0x82212020. A skeleton bone of the render graph instance[0] leads to; null without a skeleton.
SkeletonBone* ModelInstance_GetSkeletonBone(void** instance, uint32_t index)
{
    const RenderGraph* const graph = GraphOfModel(instance[0]);
    if (!RenderGraph_HasSkeleton(graph))
        return nullptr;
    SkeletonBone* bones;
    ModelInstance_GetBoneArray(graph, &bones);
    return bones + index;
}

// 0x82219C48. The bone's skeleton slot in the entity's model, or -1.
int32_t Entity_GetSkeletonBoneIndex(const Entity* entity, int16_t bone)
{
    const uint8_t* const slots = EntityModelChunk(entity, kModelBoneSlotsSlot);
    const uint8_t slot = slots ? slots[bone] : 0xFF;
    return slot == 0xFF ? -1 : slot;
}

// 0x821EE470. A point in a bone's space, through the bone and then the matrix when there is one.
void ModelNode_GetPosition(const ModelNode* point, const Matrix44* matrix, const EntityBones* bones,
                          Vec4* out)
{
    *out = Vec4{point->x, point->y, point->z, 0.0f};
    if (point->bone >= 0)
    {
        Matrix44 bone;
        EntityBones_GetMatrix(&bone, bones, point->bone);
        *out = TransformPoint(out->x, out->y, out->z, bone);
    }
    if (matrix)
        *out = TransformPoint(out->x, out->y, out->z, *matrix);
}

// 0x82220750. A skeleton bone's position through its matrix and the entity's transform.
void Entity_GetBonePosition(Entity* entity, uint16_t index, Vec4* out)
{
    Matrix44 bone;
    EntityBones_GetMatrix(&bone, EntityBoneSlot(entity), index);
    const Matrix44 m = Multiply(bone, entity->transform);
    const SkeletonBone* node = RequireBone(ModelInstance_GetSkeletonBone(entity->model, index));
    *out = TransformPoint(node->position[0], node->position[1], node->position[2], m);
}

// 0x822366E8. The angles of a skeleton bone's frame in the world.
void Entity_GetBoneAngles(Entity* entity, uint16_t index, float* out)
{
    const EntityBones* bones = EntityBoneSlot(entity);
    const SkeletonBone* node = RequireBone(ModelInstance_GetSkeletonBone(entity->model, index));
    Matrix44 bone;
    EntityBones_GetMatrix(&bone, bones, index);
    Matrix44 m = Multiply(entity->transform, bone);
    m.r[3] = TransformPoint(node->position[0], node->position[1], node->position[2], m);
    Euler_FromMatrixNormalized(out, m);
}

namespace
{
Matrix44 Translation(float x, float y, float z)
{
    return Matrix44{{{1.0f, 0.0f, 0.0f, 0.0f}, {0.0f, 1.0f, 0.0f, 0.0f}, {0.0f, 0.0f, 1.0f, 0.0f}, {x, y, z, 1.0f}}};
}

// The inlined XMMatrixAffineTransformation; origin and translation are taken with w cleared.
Matrix44 AffineTransformation(const Vec4& scale, const Vec4& origin, const Vec4& rotation, const Vec4& translation)
{
    const Vec4 o{origin.x, origin.y, origin.z, 0.0f};
    Matrix44 m = Matrix44_Scaling(scale.x, scale.y, scale.z);
    m.r[3] = Vec4{-o.x, -o.y, -o.z, 1.0f};
    m = Multiply(m, Matrix44_RotationQuaternion(rotation));
    m.r[3] = Add(Add(m.r[3], o), Vec4{translation.x, translation.y, translation.z, 0.0f});
    return m;
}

// An entity's own transform: scale scaleX times modelScale, about rotationOrigin, rotation rotation, then translation.
Matrix44 EntityLocalTransform(const Entity* entity)
{
    const float s = entity->modelScale;
    const Vec4 scale{entity->scaleX * s, entity->scaleY * s, entity->scaleZ * s, entity->scaleW * s};
    return AffineTransformation(scale, entity->rotationOrigin, entity->rotation, entity->translation);
}

// Whether x, y and z are each within 0.1 of zero, as vcmpbfp tests them.
bool WithinTenth(const Vec4& d)
{
    constexpr float kBound = 0.1f; // 0x820FF3BC
    return d.x >= -kBound && d.x <= kBound && d.y >= -kBound && d.y <= kBound && d.z >= -kBound && d.z <= kBound;
}

Vec4 Sub(const Vec4& a, const Vec4& b)
{
    return Vec4{a.x - b.x, a.y - b.y, a.z - b.z, a.w - b.w};
}
} // namespace

// 0x82282ED8. A bone's frame in the world: its position, then its matrix, then transform.
void SkeletonBone_GetWorldFrame(Matrix44* out, const EntityBones* bones, const Matrix44& transform,
                           const SkeletonBone* bone, uint16_t index)
{
    Matrix44 matrix;
    EntityBones_GetMatrix(&matrix, bones, index);
    const Matrix44 position = Translation(bone->position[0], bone->position[1], bone->position[2]);
    *out = Multiply(Multiply(position, matrix), transform);
}

// 0x8229B8B0. The Xbox reads the bone slot without checking world or model.
void Entity_GetBoneFrame(Matrix44* out, Entity* entity, uint16_t index)
{
    const auto* bones = static_cast<const EntityBones*>(
        reinterpret_cast<const ModelInstance*>(entity->model)->boneSlots[entity->world->frameIndex]);
    const SkeletonBone* bone = RequireBone(ModelInstance_GetSkeletonBone(entity->model, index));
    SkeletonBone_GetWorldFrame(out, bones, entity->transform, bone, index);
}

// 0x82253E18. A point's bone through the matrix; with local set, the point's own frame goes first.
void ModelNode_GetFrame(const ModelNode* point, const Matrix44* matrix, const EntityBones* bones,
                          Matrix44* out, int32_t local)
{
    if (point->bone == -1)
    {
        *out = *matrix;
    }
    else
    {
        const Matrix44 m = *matrix;
        Matrix44 bone;
        EntityBones_GetMatrix(&bone, bones, point->bone);
        *out = Multiply(bone, m);
    }
    if (local)
    {
        const Matrix44 frame{{{point->xAxisX, point->xAxisY, point->xAxisZ, 0.0f},
                              {point->yAxisX, point->yAxisY, point->yAxisZ, 0.0f},
                              {point->zAxisX, point->zAxisY, point->zAxisZ, 0.0f},
                              {point->x, point->y, point->z, 1.0f}}};
        *out = Multiply(frame, *out);
    }
}

// 0x821E13C8. The angles of the point's frame through its bone and the matrix.
void ModelNode_GetAngles(const ModelNode* point, const Matrix44* matrix, const EntityBones* bones, float* out)
{
    Matrix44 frame;
    ModelNode_GetFrame(point, matrix, bones, &frame, 1);
    float angles[3];
    Euler_FromMatrixNormalized(angles, frame);
    out[0] = angles[0];
    out[1] = angles[1];
    out[2] = angles[2];
}

// 0x822B0E08. The entity's model node with the id, or null.
const ModelNode* avatar_FindModelNodeById(const Entity* entity, uint16_t id)
{
    const uint8_t* const list = EntityModelChunk(entity, kModelNodesSlot);
    if (!list)
        return nullptr;
    const uint8_t* const end = list + 4 + ReadS32(list) * kModelNodeStride;
    for (const uint8_t* node = list + 4; node < end; node += kModelNodeStride)
    {
        if (ReadU16(node) == id)
            return reinterpret_cast<const ModelNode*>(node);
    }
    return nullptr;
}

// 0x822B0E88. The next model node with the id after *cursor, or the first while it's null; false when none is left.
bool avatar_FindNextModelNodeById(const Entity* entity, const ModelNode** cursor, uint16_t id)
{
    const uint8_t* const list = EntityModelChunk(entity, kModelNodesSlot);
    if (!list)
        return false;
    const uint8_t* const end = list + 4 + ReadS32(list) * kModelNodeStride;
    const uint8_t* node =
        *cursor ? reinterpret_cast<const uint8_t*>(*cursor) + kModelNodeStride : list + 4;
    for (; node < end; node += kModelNodeStride)
    {
        if (ReadU16(node) == id)
        {
            *cursor = reinterpret_cast<const ModelNode*>(node);
            return true;
        }
    }
    return false;
}

// 0x822DD730. The point through the entry's bone (its 16 bits at 8, -1 for none), then through the matrix.
void ModelSphere_TransformPoint(const uint8_t* entry, const Matrix44* matrix, const EntityBones* bones,
                                const Vec4* point, Vec4* out)
{
    Vec4 v = *point;
    const int16_t bone = static_cast<int16_t>(ReadU16(entry + 8));
    if (bone != -1)
    {
        Matrix44 m;
        EntityBones_GetMatrix(&m, bones, bone);
        v = TransformPoint(point->x, point->y, point->z, m);
    }
    *out = v;
    if (matrix)
        *out = TransformPoint(v.x, v.y, v.z, *matrix);
}

// 0x822DD3A8. The entry's point (floats at 0x10) through its bone and the matrix into out; returns how far its
// length (the float at 0x0C) along x reaches once moved the same way.
float ModelSphere_GetCentreAndRadius(const uint8_t* entry, const Matrix44* matrix, const EntityBones* bones, Vec4* out)
{
    float raw[4];
    std::memcpy(raw, entry + 0x10, sizeof(raw));
    Vec4 point{raw[0], raw[1], raw[2], 0.0f};
    ModelSphere_TransformPoint(entry, matrix, bones, &point, out);
    float length;
    std::memcpy(&length, entry + 0x0C, sizeof(length));
    point.x = length + point.x;
    ModelSphere_TransformPoint(entry, matrix, bones, &point, &point);
    // The Xbox takes the square root from a reciprocal estimate refined once.
    const Vec4 d = Sub(*out, point);
    return std::sqrt(d.x * d.x + d.y * d.y + d.z * d.z);
}

// 0x82323E28. The next entry of one of the kinds after the one given, wrapping round to the start; null when
// none matches. The Xbox walks past a null entry when after isn't in the list.
const uint8_t* Entity_FindNextModelSphere(const Entity* entity, uint32_t kinds, const uint8_t* after)
{
    if (!kinds)
        return nullptr;
    const uint8_t* const list = EntityModelChunk(entity, kModelSpheresSlot);
    if (!list)
        return nullptr;
    const int32_t count = ReadS32(list);
    const uint8_t* const first = list + 8;
    const uint8_t* entry = first;
    int32_t index = 0;
    if (after)
    {
        while (index < count && entry != after)
        {
            entry = NextModelSphere(entry);
            ++index;
        }
        entry = NextModelSphere(entry);
        ++index;
    }
    const int32_t before = index < count ? index : count;
    for (; index < count; ++index)
    {
        if (ModelSphereMatches(entry, kinds))
            return entry;
        entry = NextModelSphere(entry);
    }
    entry = first;
    for (int32_t i = 0; i < before; ++i)
    {
        if (ModelSphereMatches(entry, kinds))
            return entry;
        entry = NextModelSphere(entry);
    }
    return nullptr;
}

// 0x82323F90. The next node of the kinds after *node: its point and its reach into scale. Without one, the
// entity's position and scale; without an entity, zero and 1.
void Entity_GetNextModelSphere(Entity* entity, float* scale, Vec4* out, uint32_t kinds, const void** node)
{
    if (!entity)
    {
        *out = Vec4{kVecZero.x, kVecZero.y, kVecZero.z, kVecZero.w};
        *scale = 1.0f;
        return;
    }
    const uint8_t* const found =
        Entity_FindNextModelSphere(entity, kinds, static_cast<const uint8_t*>(*node));
    if (!found)
    {
        *out = entity->position;
        *scale = entity->modelScale * entity->capsuleRadius * entity->scaleZ;
        return;
    }
    *node = found;
    Vec4 point;
    *scale = ModelSphere_GetCentreAndRadius(found, &entity->transform, EntityBoneSlot(entity), &point);
    *out = point;
}

// 0x82324058. The next model node with the id after *node, else the first: its position and angles in the world.
// Without one, the entity's position; without an entity, zero.
void Entity_GetNextModelNode(Entity* entity, Vec4* out, float* angles, uint16_t id, const void** node)
{
    if (!entity)
    {
        *out = Vec4{kVecZero.x, kVecZero.y, kVecZero.z, kVecZero.w};
        return;
    }
    const ModelNode* found = nullptr;
    auto* cursor = reinterpret_cast<const ModelNode**>(node);
    if (*cursor && avatar_FindNextModelNodeById(entity, cursor, id))
        found = *cursor;
    else
        found = avatar_FindModelNodeById(entity, id);
    if (!found)
    {
        *out = entity->position;
        return;
    }
    ModelNode_GetPosition(found, &entity->transform, EntityBoneSlot(entity), out);
    ModelNode_GetAngles(found, &entity->transform, EntityBoneSlot(entity), angles);
    *node = found;
}

// 0x8229C308. The parent's anchor frame, moved so point lands on it unless one of them is already within 0.1.
// With the anchor near point, out is left as it was.
void Entity_GetFrameFromAttachPoints(Entity* entity, Matrix44* out, const ModelNode* point,
                                 const ModelNode* anchor)
{
    Entity* const parent = Entity_GetParent(entity);
    Matrix44 frame;
    ModelNode_GetFrame(anchor, &parent->transform, EntityBoneSlot(parent), &frame, 1);
    const Vec4 origin = TransformPoint(0.0f, 0.0f, 0.0f, frame);
    const Vec4 position = entity->position;
    Vec4 at;
    ModelNode_GetPosition(point, &entity->transform, EntityBoneSlot(entity), &at);
    if (!WithinTenth(Sub(origin, position)) && !WithinTenth(Sub(origin, at)))
    {
        *out = frame;
        return;
    }
    if (WithinTenth(Sub(origin, at)))
        return;
    const Vec4 t = Add(origin, Sub(position, at));
    *out = Multiply(frame, Translation(t.x, t.y, t.z));
}

// 0x8229D650. Releases both player slots the entity holds; when one was held, the level script hears of it.
bool avatar_Hide(Entity* entity, int32_t freeEnvironment)
{
    bool released = false;
    for (int32_t slot = 0; slot < 2; ++slot)
    {
        if (avatar_HideInSlot(entity, slot, freeEnvironment))
            released = true;
    }
    if (released)
        LevelScript_RecordVisibility(entity);
    return released;
}

// 0x8229D4A0. Shows the entity in both player slots; when it wasn't in one, the level script hears of it.
bool avatar_Show(Entity* entity, GameWorld* world)
{
    bool shown = false;
    for (int32_t slot = 0; slot < 2; ++slot)
    {
        if (avatar_ShowInSlot(entity, world, slot))
            shown = true;
    }
    if (shown)
        LevelScript_RecordVisibility(entity);
    return shown;
}

// 0x8229D500. Puts the entity in the slot's three world lists unless it's there; in slot 0 its model's lights, and
// those of the attachments, go into the world environment. False while removalLink is set.
bool avatar_ShowInSlot(Entity* entity, GameWorld* world, int32_t slot)
{
    constexpr float kNotYet = -1.0f; // flt_820FF2E8
    if (entity->removalLink.prev)
        return false;
    if (entity->isShownInSlot[slot])
        return true;
    for (auto& lists : world->shownEntities)
    {
        auto* const item = static_cast<ShownEntityEntry*>(InlineArray_Push(&lists[slot]));
        item->unk04 = kNotYet;
        item->entity = entity;
        item->unk08 = 0;
    }
    entity->isShownInSlot[slot] = 1;
    if (slot == 0)
    {
        if (auto* const instance = reinterpret_cast<ModelInstance*>(entity->model))
        {
            ModelInstance_AddLights(instance, world);
            for (int32_t i = 0; i < instance->attachmentCount; ++i)
            {
                if (!instance->attachments[i].firstChild)
                    ModelInstance_AddLights(instance->attachments[i].instance, world);
            }
            ModelInstance_PlaceLights(instance, world->environment, entity->transform, 1);
        }
    }
    LevelScript_RecordVisibility(entity);
    return true;
}

// 0x8229D6B0. Takes the entity out of the slot's three world lists and clears its isShownInSlot entry. For slot 0
// with freeEnvironment set, its model instance's world environment entries go too.
bool avatar_HideInSlot(Entity* entity, int32_t slot, int32_t freeEnvironment)
{
    if (!entity->isShownInSlot[slot])
        return false;
    GameWorld* const world = reinterpret_cast<WorldEntityObject*>(entity)->world;
    for (auto& lists : world->shownEntities)
    {
        InlineArray& list = lists[slot];
        auto* const end = InlineArray_End<ShownEntityEntry>(list);
        for (auto* item = InlineArray_Begin<ShownEntityEntry>(list); item < end; ++item)
        {
            if (item->entity == entity)
            {
                InlineArray_Remove(&list, item);
                break;
            }
        }
    }
    entity->isShownInSlot[slot] = 0;
    if (freeEnvironment && slot == 0)
    {
        if (auto* const instance = reinterpret_cast<ModelInstance*>(entity->model))
            ModelInstance_RemoveLights(instance, world);
    }
    LevelScript_RecordVisibility(entity);
    return true;
}

// 0x822EF708. Params for a type 17 object on the entity, with tag 7 and the value.
void EntityAvatarFxMotionBlurParams_Init(void* out, Entity* entity, float value)
{
    auto* const params = static_cast<EntityAvatarFxMotionBlurParams*>(out);
    AvatarParams_InitDefaults(params);
    params->size = sizeof(EntityAvatarFxMotionBlurParams);
    ObjCreateParams_SetTag(params, 7);
    String_Printf(params->definitionName, sizeof(params->definitionName), "objDefId_%s", ObjectType_Name(17));
    params->modelScale = entity->modelScale;
    params->worldAddress = Caff_Address(reinterpret_cast<WorldEntityObject*>(entity)->world);
    params->duration = value;
    params->sourceEntityAddress = Caff_Address(entity);
    params->startOpacity = 0x80;
    params->unk1DC = 0;
    params->targetScale = {entity->scaleX, entity->scaleY, entity->scaleZ, entity->scaleW};
}

// 0x823A5B18. Adds the entity's frame step to the time, then takes 1/30 s steps (1/25 s in 50 Hz mode) off it; at
// each step, until one is made, a type 17 object is made with the rate when that is positive. True once made.
bool Entity_SpawnMotionBlur(Entity* entity, float rate, float* time)
{
    const bool fiftyHz = g_fiftyHzVideo && !g_forceSixtyHz;
    *time += entity->frameTime;
    const float step = 1.0f / static_cast<float>((fiftyHz ? 50 : 60) / 2);
    bool made = false;
    while (*time - step > 0.0f)
    {
        *time -= step;
        if (made)
            continue;
        if (rate > 0.0f)
        {
            EntityAvatarFxMotionBlurParams params;
            EntityAvatarFxMotionBlurParams_Init(&params, entity, rate);
            made = Object_Create(ObjectTypes_Find(ObjCreateParams_ClassName(&params)), &params, nullptr) != nullptr;
        }
    }
    return made;
}

// 0x823A5D18. avatar_Hide, freeing environment entries; with a grid box, raises its count and visibleBoxRemovedCount.
bool Entity_RemoveFromVisibleList(Entity* entity)
{
    avatar_Hide(entity, 1);
    if (entity->targetBox)
    {
        TargetBox_RaiseRemovedCount(entity->targetBox);
        ++entity->visibleBoxRemovedCount;
    }
    return true;
}

// 0x823A5D68. Keeps queryMask in savedQueryMask and clears it, lowers collidesCount and, with a grid box, raises its
// count and physicalBoxRemovedCount.
bool Entity_RemoveFromPhysicalList(Entity* entity, bool unk)
{
    entity->savedQueryMask = entity->queryMask;
    entity->queryMask = 0;
    if (unk)
    {
        ++entity->queriesOffCount;
        ++entity->keyframedCount;
    }
    --entity->collidesCount;
    if (entity->targetBox)
    {
        TargetBox_RaiseRemovedCount(entity->targetBox);
        ++entity->physicalBoxRemovedCount;
    }
    return true;
}

// 0x823A5E00. avatar_Show; with a grid box and visibleBoxRemovedCount raised, lowers it, and the box's count once
// it reaches 0. While it stays above 0 the box's count is raised instead.
bool Entity_ReturnToVisibleList(Entity* entity)
{
    avatar_Show(entity, entity->world);
    TargetBox* const box = entity->targetBox;
    if (box && entity->visibleBoxRemovedCount)
    {
        if (--entity->visibleBoxRemovedCount)
            TargetBox_RaiseRemovedCount(box);
        else
            --box->removedCount;
    }
    return true;
}

// 0x82208878. Rebuilds attachment's parent frame by its mode, then the inverse.
void Entity_UpdateParentFrame(Entity* entity)
{
    EntityAttachment* const block = entity->attachment;
    switch (block->parent ? block->parentedAttachMode : block->attachMode)
    {
    case 1:
        block->parentFrame = Entity_GetParent(entity)->transform;
        break;
    case 2:
    {
        const uint16_t index = static_cast<uint16_t>(block->parentPoint.index);
        Matrix44 m;
        Entity_GetBoneFrame(&m, Entity_GetParent(entity), index);
        block->parentFrame = m;
        break;
    }
    case 3:
    {
        const ModelNode* point = block->parentPoint.point;
        Entity* const parent = Entity_GetParent(entity);
        ModelNode_GetFrame(point, &parent->transform, EntityBoneSlot(parent), &block->parentFrame, 1);
        break;
    }
    case 4:
        Entity_GetFrameFromAttachPoints(entity, &block->parentFrame, block->ownPoint, block->parentPoint.point);
        break;
    default:
        break;
    }
    block->inverseParentFrame = Matrix_Inverse(block->parentFrame);
}

// 0x82217AC8. Rebuilds transform and inverseTransform, through the parent frame when there is one.
int32_t Entity_UpdateTransform(Entity* entity)
{
    if (Entity_GetParentKind(entity))
    {
        const Matrix44 local = EntityLocalTransform(entity);
        Entity_UpdateParentFrame(entity);
        entity->transform = Multiply(local, entity->attachment->parentFrame);
        entity->inverseTransform = Matrix_Inverse(entity->transform);
    }
    else if (!entity->hasTransform)
    {
        const Matrix44 m = EntityLocalTransform(entity);
        entity->inverseTransform = Matrix_Inverse(m);
        entity->hasTransform = 1;
        entity->transform = m;
    }
    const int32_t result = Entity_GetParentKind(entity);
    entity->position = result ? TransformPoint(0.0f, 0.0f, 0.0f, entity->transform) : entity->translation;
    return result;
}

// 0x82549510. Moves the object back by capsuleBase scaled by modelScale * scaleZ, then rebuilds its transform.
void Entity_PlaceByBase(Object* object)
{
    auto* const entity = reinterpret_cast<Entity*>(object);
    const float s = entity->modelScale * entity->scaleZ;
    const Vec4 offset = Scale(entity->capsuleBase, s);
    if (offset.x == 0.0f && offset.y == 0.0f && offset.z == 0.0f)
        return;
    const Vec4 position = Sub(entity->position, offset);
    if (Entity_GetParentKind(entity))
        entity->translation = TransformPoint(position.x, position.y, position.z, entity->attachment->inverseParentFrame);
    else
        entity->translation = position;
    entity->wantedPosition = entity->translation;
    entity->hasTransform = 0;
    Entity_UpdateTransform(entity);
}

// 0x821ECDE8
Entity* World_GetNearestPlayerActor(GameWorld* world, Entity* entity, float* distance)
{
    Entity* nearest = nullptr;
    float nearestSq = FLT_MAX;
    for (const WorldPlayerActor* it = world->playerActors; it < world->playerActorsEnd; ++it)
    {
        if (!Entity_PassesQueryFlags(entity, it->actor, 0))
            continue;
        const Vec4 offset = Sub(entity->position, it->actor->position);
        const float distanceSq = offset.x * offset.x + offset.y * offset.y + offset.z * offset.z;
        if (nearest && distanceSq >= nearestSq)
            continue;
        nearest = it->actor;
        nearestSq = distanceSq;
    }
    if (nearest && distance)
        *distance = std::sqrt(nearestSq);
    return nearest;
}

// 0x823D0C48
void Entity_StartWarp(Entity* entity, const Vec4* point, const float* angles, const Vec4* velocity, int32_t retry,
                          int32_t effect)
{
    entity->warpPosition = *point;
    entity->warpRotation = Quat_Normalize(Quat_FromEuler(angles));
    entity->warpVelocity = velocity ? *velocity : Vec4{};
    entity->warpRetries = static_cast<uint8_t>(retry);
    entity->warpHasEffect = static_cast<uint8_t>(effect);
    entity->isWarpWaiting = 1;
    entity->warpStage = -1;
    if (g_isOnline)
        entity->warpRemakesVehicle = 0;
}

// 0x822052E8
void Entity_GetScaledLocalBox(const Entity* entity, Vec4* min, Vec4* max)
{
    const float s = entity->modelScale * entity->scaleZ;
    if (min)
        *min = Scale(entity->localBoxMin, s);
    if (max)
        *max = Scale(entity->localBoxMax, s);
}

// 0x8227D818. Gives the entity the player; a signed-in player present also binds a user or kind 5 pad and sets
// padIndex. The Xbox reads the pad's kind without checking it.
void Entity_SetPlayer(Entity* entity, Profile* player)
{
    constexpr int32_t kPadUser = 3;
    constexpr int32_t kPadKind5 = 5;
    WorldPad* const pad = entity->pad;
    entity->player = player;
    const bool bindable = pad->kind == kPadUser || pad->kind == kPadKind5;
    if (!player->isLocal || player->isAI)
        return;
    if (bindable)
        pad->bindProfile(pad, player);
    entity->padIndex = player->padIndex;
}

// 0x82217510. Places the entity at the point, through its parent frame when it has one, turned by the normalized
// rotation (zero stays zero); the Xbox normalizes with vrsqrtefp and a Newton step.
int32_t Entity_SetPositionAndRotation(Entity* entity, const Vec4& position, const Vec4& rotation)
{
    const float dot = rotation.x * rotation.x + rotation.y * rotation.y + rotation.z * rotation.z +
                      rotation.w * rotation.w;
    entity->hasTransform = 0;
    Vec4 q = {0.0f, 0.0f, 0.0f, 0.0f};
    if (dot != 0.0f)
        q = Scale(rotation, 1.0f / std::sqrt(dot));
    entity->rotation = q;
    entity->wantedRotation = q;
    if (Entity_GetParentKind(entity))
        entity->translation = TransformPoint(position.x, position.y, position.z, entity->attachment->inverseParentFrame);
    else
        entity->translation = position;
    entity->hasTransform = 0;
    entity->wantedPosition = entity->translation;
    return Entity_UpdateTransform(entity);
}

// 0x82218508. The angles of the entity's own rotation, without its parent frame's.
void Entity_GetLocalAngles(const Entity* entity, float* out)
{
    QuaternionToAngles(entity->rotation, out);
}

// 0x82214528. The first slot's root translation, scaled by scaleZ, when its animation moves the root.
bool Entity_GetRootTranslation(const Entity* entity, Vec4* out)
{
    const EntityAnimSlots* const slots = entity->animSlots;
    if (!slots)
        return false;
    RootTransform* transform;
    Pose_GetRootTransform(slots->slots[0]->pose, &transform);
    if (!(transform->flags & 0x70))
        return false;
    const float scale = entity->scaleZ;
    *out = Vec4{transform->translation[0] * scale, transform->translation[1] * scale, transform->translation[2] * scale, 0.0f};
    return true;
}

// 0x82214750. The slots' root rotation as angles, when their animation turns the root.
bool Entity_GetRootTurn(const Entity* entity, float* out)
{
    const EntityAnimSlots* const slots = entity->animSlots;
    if (!slots)
        return false;
    RootTransform* transform;
    Pose_GetRootTransform(slots->pose, &transform);
    if (!(transform->flags & 7))
        return false;
    if (transform->usesQuaternion)
    {
        const Vec4 q{transform->rotation[0], transform->rotation[1], transform->rotation[2], transform->rotationW};
        QuaternionToAngles(q, out);
    }
    else
    {
        out[0] = transform->rotation[0];
        out[1] = transform->rotation[1];
        out[2] = transform->rotation[2];
    }
    return true;
}

// 0x82224670. Sets the entity's rotation and wantedRotation from the angles; rebuilds its transform unless told not to.
void Entity_SetAngles(Entity* entity, const float* angles, int32_t keepTransform)
{
    entity->hasTransform = 0;
    const Vec4 rotation = Quat_Normalize(Quat_FromEuler(angles));
    entity->rotation = rotation;
    entity->wantedRotation = rotation;
    if (!keepTransform)
        Entity_UpdateTransform(entity);
}

// 0x82218BA0. Steps the entity's anim player and, if the entity uses root motion, moves and turns it by that.
void Entity_StepAnimPlayer(Entity* entity)
{
    if (!entity->animPlayer)
        return;
    AnimPlayer_Step(entity->animPlayer, entity->frameTime);
    if (!entity->usesRootMotion)
        return;

    const Vec4 position = entity->translation;
    float angles[3];
    Entity_GetLocalAngles(entity, angles);
    bool moved = false;
    Vec4 translation{0.0f, 0.0f, 0.0f, 0.0f};
    if (Entity_GetRootTranslation(entity, &translation))
        moved = true;
    float turn[3] = {0.0f, 0.0f, 0.0f};
    if (Entity_GetRootTurn(entity, turn))
        moved = true;
    if (!moved)
        return;

    const float turned[3] = {angles[0] + turn[0], angles[1] + turn[1], angles[2] + turn[2]};
    const Vec4 offset = Vector3_RotateByEuler(turned, translation);
    entity->hasTransform = 0;
    entity->translation = Vec4{position.x + offset.x, position.y + offset.y, position.z + offset.z, position.w + offset.w};
    entity->wantedPosition = entity->translation;
    Entity_UpdateTransform(entity);
    Entity_SetAngles(entity, turned, 0);
}

// 0x82219CA0. The entity's colour: colour blended toward white by colourWeight, then with pulseTimeLeft set, a pulse
// added to rgb.
Vec4 Entity_GetColour(const Entity* entity)
{
    const float weight = entity->colourWeight;
    Vec4 colour{(entity->colour.x - 1.0f) * weight + 1.0f, (entity->colour.y - 1.0f) * weight + 1.0f,
                (entity->colour.z - 1.0f) * weight + 1.0f, (entity->colour.w - 1.0f) * weight + 1.0f};
    if (entity->pulseTimeLeft != 0.0f)
    {
        const float pulse = (Math_PolynomialSin(entity->pulseTimeLeft * 20.0f) * 0.5f + 0.5f) * entity->pulseStrength;
        colour.x += pulse;
        colour.y += pulse;
        colour.z += pulse;
    }
    return colour;
}

// 0x8221F138. The eight corners of the box localBoxMin..localBoxMax, through transform.
void avatar_GetWorldBoxCorners(const Entity* entity, Vec4* out)
{
    // The signs of x, y and z per corner, as the masks at 0x82115DC0 pick them.
    static constexpr float kSigns[8][3] = {{-1, -1, -1}, {1, -1, -1}, {-1, -1, 1}, {1, -1, 1},
                                           {1, 1, 1},    {-1, 1, -1}, {1, 1, -1},  {-1, 1, 1}};
    const Vec4 center = Scale(Add(entity->localBoxMin, entity->localBoxMax), 0.5f);
    const Vec4 half = Sub(entity->localBoxMax, center);
    const Matrix44& m = entity->transform;
    for (int i = 0; i < 8; ++i)
    {
        const float x = center.x + kSigns[i][0] * half.x;
        const float y = center.y + kSigns[i][1] * half.y;
        const float z = center.z + kSigns[i][2] * half.z;
        out[i] = Add(Add(Add(Scale(m.r[2], z), m.r[3]), Scale(m.r[1], y)), Scale(m.r[0], x));
    }
}

// 0x8221F0B8. The world box around the corners.
void avatar_GetWorldAabb(const Entity* entity, Vec4* min, Vec4* max)
{
    Vec4 corners[8];
    avatar_GetWorldBoxCorners(entity, corners);
    *min = corners[0];
    *max = corners[0];
    for (int i = 1; i < 8; ++i)
    {
        const Vec4& c = corners[i];
        *min = Vec4{std::fmin(min->x, c.x), std::fmin(min->y, c.y), std::fmin(min->z, c.z), std::fmin(min->w, c.w)};
        *max = Vec4{std::fmax(max->x, c.x), std::fmax(max->y, c.y), std::fmax(max->z, c.z), std::fmax(max->w, c.w)};
    }
}

// 0x82234CA8. A vector turned by three angles: about x, then y, then z.
Vec4 Vector3_RotateByEulerXYZ(const float* angles, const Vec4& v)
{
    float s;
    float c;
    Math_SinCos(angles[0], &s, &c);
    const float a = v.y * s + v.z * c;
    const float b = v.y * c - v.z * s;

    Math_SinCos(angles[1], &s, &c);
    const float z = a * c - v.x * s;
    const float d = v.x * c + a * s;

    Math_SinCos(angles[2], &s, &c);
    return Vec4{d * c - b * s, d * s + b * c, z, 0.0f};
}

// 0x82235310. The vehicle body's box: local is the shape's own, else it's the world box less the body's position. False
// without a body or shape.
bool Vehicle_GetBodyBox(Entity* vehicle, Vec4* min, Vec4* max, bool local)
{
    void* const body = vehicle->rigidBody;
    if (!body)
        return false;
    const void* const shape = HavokEntity_Shape(body);
    if (!shape)
        return false;
    // The local transform's last row is all zero.
    Matrix44 transform{{{1.0f, 0.0f, 0.0f, 0.0f}, {0.0f, 1.0f, 0.0f, 0.0f}, {0.0f, 0.0f, 1.0f, 0.0f}, {}}};
    if (!local)
        hkpMotion_approxTransformAt(HavokEntity_Motion(body), hkpWorld_GetCurrentTime(HavokEntity_World(body)), &transform);
    Vec4 aabb[2];
    HavokShape_GetAabb(shape, &transform, 0.0f, aabb);
    *min = aabb[0];
    *max = aabb[1];
    if (!local)
    {
        Vec4 at = HavokRigidBody_GetCurrentPosition(body);
        *min = Vec4{min->x - at.x, min->y - at.y, min->z - at.z, min->w - at.w};
        at = HavokRigidBody_GetCurrentPosition(body);
        *max = Vec4{max->x - at.x, max->y - at.y, max->z - at.z, max->w - at.w};
    }
    return true;
}

// 0x82231190. An entity sound point's forward axis: its bone's when it has one, else the entity's unscaled.
// The Xbox takes a reciprocal estimate of the scale.
void Entity_GetSoundPointForward(Entity* entity, int32_t index, Vec4* out)
{
    const uint16_t bone = Entity_AudioPoints(entity)[index].bone;
    if (bone != 0xFFFF)
    {
        float angles[3];
        Entity_GetBoneAngles(entity, bone, angles);
        *out = Vector3_RotateByEulerXYZ(angles, Vec4{kVecUnitZ.x, kVecUnitZ.y, kVecUnitZ.z, kVecUnitZ.w});
        return;
    }
    *out = Scale(entity->transform.r[2], 1.0f / (entity->modelScale * entity->scaleZ));
}

// 0x8221EEB8. A point distance along the direction of angles a and b from base.
Vec4 Vector3_MoveAlongAngles(const Vec4& base, float a, float b, float distance)
{
    float sa;
    float ca;
    float sb;
    float cb;
    Math_SinCos(a, &sa, &ca);
    Math_SinCos(b, &sb, &cb);
    const float horizontal = ca * distance;
    return Vec4{base.x + horizontal * sb, base.y - sa * distance, base.z + horizontal * cb, base.w};
}

// 0x8221E908. The camera's facing: from its angles with flag 1, else its orientation turned onto -z.
void Camera_GetDirection(const Camera* camera, Vec4* out)
{
    if (camera->flags & kCameraFlagUsesAngles)
    {
        *out = Vector3_MoveAlongAngles(Vec4{0.0f, 0.0f, 0.0f, 0.0f}, camera->pitch, camera->yaw, -1.0f);
        return;
    }
    const Vec4 forward{kVecNegUnitZ.x, kVecNegUnitZ.y, kVecNegUnitZ.z, kVecNegUnitZ.w};
    *out = Vec3_Normalize(Quat_Rotate(camera->rotation, forward));
}

// 0x82261F10. The camera's orientation: from its pitch, yaw and roll with flag 1, else rotation.
// The Xbox inlines XMQuaternionRotationRollPitchYaw's polynomial sin and cos, then normalises.
void Camera_GetRotation(const Camera* camera, Vec4* orientation)
{
    if (!(camera->flags & kCameraFlagUsesAngles))
    {
        *orientation = camera->rotation;
        return;
    }
    const float sp = std::sin(camera->pitch * 0.5f);
    const float cp = std::cos(camera->pitch * 0.5f);
    const float sy = std::sin(camera->yaw * 0.5f);
    const float cy = std::cos(camera->yaw * 0.5f);
    const float sr = std::sin(camera->roll * 0.5f);
    const float cr = std::cos(camera->roll * 0.5f);
    const Vec4 q{sp * cy * cr + cp * sy * sr, cp * sy * cr - sp * cy * sr, cp * cy * sr - sp * sy * cr,
                 cp * cy * cr + sp * sy * sr};
    const float lengthSq = q.x * q.x + q.y * q.y + q.z * q.z + q.w * q.w;
    *orientation = lengthSq == 0.0f ? Vec4{0.0f, 0.0f, 0.0f, 0.0f} : Scale(q, 1.0f / std::sqrt(lengthSq));
}

// 0x82249F50. XMQuaternionRotationRollPitchYaw, whose polynomial sin and cos the Xbox inlines.
void Quat_FromPitchYawRoll(Vec4* out, float pitch, float yaw, float roll)
{
    const float angles[3] = {pitch, yaw, roll};
    *out = Quat_FromEuler(angles);
}

// 0x8221D328. The highest water body over a point; height starts at -FLT_MAX.
bool LevelWater_GetHeight(LevelWater* water, const float* point, float* height, LevelWaterHit* hit, int32_t ignoresWaves)
{
    bool found = false;
    if (hit)
    {
        hit->waterKind = 0;
        hit->body = nullptr;
    }
    *height = -FLT_MAX;
    if (water->skipsBodies || water->bodyCount <= 0)
        return false;

    for (int32_t i = 0; i < water->bodyCount; ++i)
    {
        LevelWaterBody* const body = water->bodies[i];
        if (!body)
            continue;
        const float h = LevelWaterBody_GetHeight(body, point[0], point[1], point[2], ignoresWaves);
        if (h <= *height)
            continue;
        *height = h;
        found = true;
        if (hit)
        {
            hit->body = body;
            hit->waterKind = body->sheet->waterKind;
        }
    }
    return found;
}

namespace
{
int32_t g_forcesFullCurrentPush = 0; // 0x82E294D8, nothing sets it; while set, every current pushes at 10
float g_rippleFrameShift = 0.0f;   // 0x82E294DC, nothing sets it; shifts the single ripple frame

constexpr float kByteScale = 1.0f / 255.0f; // flt_82109874
constexpr float kWaveReach = 3.0f;          // flt_8210219C, and flt_82109944 below

// The fraction past the value's floor, as the Xbox's round of value - 0.49999999 gives it.
float WaveFraction(float value)
{
    return value - static_cast<float>(std::llrint(static_cast<double>(value) - 0.49999999));
}

// Whether the point is in the triangle of (x, z) pairs, edges included.
bool WaterTriangleContains(const float* t, float x, float z)
{
    const float c0 = (t[3] - t[1]) * (x - t[0]) - (t[2] - t[0]) * (z - t[1]);
    const float c1 = (t[5] - t[3]) * (x - t[2]) - (t[4] - t[2]) * (z - t[3]);
    if (c1 * c0 < 0.0f)
        return false;
    const float c2 = (t[1] - t[5]) * (x - t[4]) - (t[0] - t[4]) * (z - t[5]);
    return c2 * c0 >= 0.0f;
}

bool WaterPieceContains(const LevelWaterGridPiece& piece, float x, float z)
{
    for (int32_t i = 0; i < piece.triangleCount; ++i)
    {
        if (WaterTriangleContains(CaffAt<const float>(piece.triangles) + i * 6, x, z))
            return true;
    }
    return false;
}

// Whether the height is within the waves' reach of the surface.
bool InWaveReach(const LevelWaterSheet* sheet, float above)
{
    const float range = sheet->swellHeight > sheet->rippleHeight ? sheet->swellHeight : sheet->rippleHeight;
    return !(above > range + kWaveReach) && !(above <= -kWaveReach);
}
} // namespace

// 0x8221D050. The body's surface over (x, z), or -FLT_MAX off its sheet: a grid piece's when one holds the point,
// else the sheet's with the current's and, near y, the waves' lift; ignoresWaves leaves the waves out.
float LevelWaterBody_GetHeight(LevelWaterBody* body, float x, float y, float z, int32_t ignoresWaves)
{
    constexpr float kParallel = 1e-5f; // flt_82109B08
    const LevelWaterSheet* const sheet = body->sheet;
    const Vec4 alongU = Sub(sheet->cornerU, sheet->corner);
    const Vec4 alongV = Sub(sheet->cornerV, sheet->corner);
    const float det = alongV.z * alongU.x - alongU.z * alongV.x;
    float u = 0.0f;
    float v = 0.0f;
    if (std::fabs(det) > kParallel)
    {
        const float dx = x - sheet->corner.x;
        const float dz = z - sheet->corner.z;
        v = (dz * alongU.x - dx * alongU.z) / det;
        u = (dx * alongV.z - dz * alongV.x) / det;
    }
    if (u < 0.0f || u > 1.0f || v < 0.0f || v > 1.0f)
        return -FLT_MAX;

    if (sheet->gridEnabled && body->layerEnabled[1])
    {
        const LevelWaterGrid* const grid = sheet->grid;
        const int32_t column = static_cast<int32_t>((x - grid->origin.x) / grid->cellSize.x);
        const int32_t row = static_cast<int32_t>((z - grid->origin.z) / grid->cellSize.z);
        if (column >= 0 && column < grid->columnCount && row >= 0 && row < grid->rowCount)
        {
            const int32_t cell = grid->rowCount * row + column;
            float height = y;
            const LevelWaterGridCell& entry = CaffAt<const LevelWaterGridCell>(grid->cells)[cell];
            if (entry.pieceCount && LevelWaterBody_GetGridHeight(body, cell, &height, x, z, u, v, ignoresWaves))
                return height;
        }
    }

    if (!sheet->sheetEnabled || !body->layerEnabled[0] || LevelWaterBody_IsHole(body, u, v))
        return -FLT_MAX;
    float height = sheet->corner.y;
    if (body->hasCurrent)
        height += LevelWaterBody_GetCurrentLift(body, x, z);
    if (sheet->isBuilt && InWaveReach(sheet, y - height))
        height += ignoresWaves ? 0.0f : LevelWaterBody_GetWaveLift(body, x, z, u, v);
    return body->layers[0].height + height;
}

// 0x82220538. The last grid piece in the cell over (x, z) and its lift, the waves' once the height is near one;
// a kind 1 piece above the height ends the search. height goes in as the point's and comes out as -FLT_MAX or that.
bool LevelWaterBody_GetGridHeight(LevelWaterBody* body, int32_t cell, float* height, float x, float z, float u,
                                 float v, int32_t ignoresWaves)
{
    const LevelWaterSheet* const sheet = body->sheet;
    const LevelWaterGridCell& entry = CaffAt<const LevelWaterGridCell>(sheet->grid->cells)[cell];
    const auto* const pieces = CaffAt<const LevelWaterGridPiece>(entry.pieces);
    float best = -FLT_MAX;
    bool found = false;
    bool waved = false;
    float lift = 0.0f;
    for (int32_t i = 0; i < entry.pieceCount; ++i)
    {
        const LevelWaterGridPiece& piece = pieces[i];
        if (!WaterPieceContains(piece, x, z))
            continue;
        if (piece.stopsSearch == 1)
        {
            if (piece.height > *height)
                break;
            continue;
        }
        if (!waved)
        {
            // Out of reach, the lift takes the layer's offset again on the next piece.
            if (InWaveReach(sheet, *height - piece.height))
            {
                waved = true;
                if (sheet->isBuilt)
                    lift = ignoresWaves ? 0.0f : LevelWaterBody_GetWaveLift(body, x, z, u, v);
            }
            lift = body->layers[1].height + lift;
        }
        found = true;
        best = piece.height + lift;
    }
    *height = best;
    return found;
}

// 0x82389068. Whether the sheet's hole mask is set at (u, v).
bool LevelWaterBody_IsHole(const LevelWaterBody* body, float u, float v)
{
    const LevelWaterSheet* const sheet = body->sheet;
    const int32_t column = static_cast<int32_t>(static_cast<float>(sheet->holeMask->width - 1) * u);
    const int32_t row = static_cast<int32_t>(static_cast<float>(sheet->holeMask->height - 1) * v);
    const int32_t index = column + sheet->holeMaskStride * row;
    return index >= 0 && index < sheet->holeMaskRowCount * sheet->holeMaskStride && sheet->holeMaskTexels[index] != 0;
}

// 0x82388EE8. The current's lift at (x, z): its strength by the falloff's red across its reach.
float LevelWaterBody_GetCurrentLift(const LevelWaterBody* body, float x, float z)
{
    const TextureAsset* const falloff = body->sheet->currentFalloff;
    if (!falloff)
        return 0.0f;
    const int32_t width = falloff->width;
    if (!static_cast<uint8_t>(TextureAsset_GetFrameCount(falloff)))
        return 0.0f;
    const float dx = x - body->currentX;
    const float dz = z - body->currentZ;
    const float reach = body->currentTime / body->currentDuration * body->currentRadius + 1.0f;
    if (std::fabs(dx) > reach || std::fabs(dz) > reach)
        return 0.0f;
    const float t = std::sqrt(dz * dz + dx * dx) / reach;
    const float capped = t < 1.0f ? t : 1.0f;
    const float at = capped >= 0.0f ? capped : 0.0f;
    const uint32_t texel = Texture_SampleDxt5FirstRow(*body->sheet->currentFalloffBlocks, width,
                                                       static_cast<int32_t>(static_cast<float>(width - 1) * at));
    return LevelWaterBody_GetCurrentStrength(body) * (static_cast<float>((texel >> 16) & 0xFF) * kByteScale);
}

// 0x82225CE0. The waves' lift at (x, z), (u, v) on the sheet: a swell from a 12-layer volume, blended toward
// animated ripples by the wave texture's blue and alpha, then lowered by the hole mask.
float LevelWaterBody_GetWaveLift(const LevelWaterBody* body, float x, float z, float u, float v)
{
    constexpr int32_t kLayers = 12; // flt_820FF0E4
    constexpr float kPhaseRate = 4.77f; // flt_82109D70
    constexpr float kTimeRate = 0.1f;   // flt_820FF3BC
    const LevelWaterSheet* const sheet = body->sheet;
    const float swell = sheet->swellHeight;
    if (swell == 0.0f && sheet->rippleHeight == 0.0f)
        return 0.0f;
    const int32_t size = sheet->waveTextureSize;
    const int32_t volume = sheet->swellVolumeSize;
    const int32_t maskSize = sheet->holeMaskSize;
    const int32_t column = static_cast<int32_t>(static_cast<float>(size - 1) * u);
    const int32_t row = static_cast<int32_t>(static_cast<float>(size - 1) * v);
    const uint32_t color = Texture_SampleDxt5Color(sheet->waveBlocks, size, column, row);
    const uint8_t alpha = Texture_SampleDxt5Alpha(sheet->waveBlocks, size, column, row);
    const float ripples = static_cast<float>(color & 0xFF) * kByteScale;
    const float phase = static_cast<float>(alpha) * kByteScale;

    float height = 0.0f;
    if (swell > 0.0f)
    {
        const float scale = static_cast<float>(volume - 1);
        const int32_t mask = (volume - 1) >> 3;
        const float layerAt = (static_cast<float>((color >> 8) & 0xFF) * kByteScale * sheet->swellPhaseSpread +
                               sheet->swellSpeed * sheet->swellTime + sheet->swellOffset) *
                              static_cast<float>(kLayers);
        const int32_t across = (static_cast<int32_t>(sheet->swellScale * x * scale) >> 3) & mask;
        const int32_t down = (static_cast<int32_t>(sheet->swellScale * z * scale) >> 3) & mask;
        const int32_t layer = static_cast<int32_t>(layerAt);
        const float blend = WaveFraction(layerAt);
        const auto sample = [&](int32_t index) {
            return static_cast<float>(sheet->swellTexels[(sheet->swellRowCount * (index % kLayers) + down) * sheet->swellStride + across]) *
                   kByteScale;
        };
        float value = sample(layer);
        if (blend > 0.0f)
            value = sample(layer + 1) * blend + (1.0f - blend) * value;
        height = swell * value;
    }

    if (ripples > 0.0f)
    {
        const TextureAsset* const frames = sheet->rippleFrames;
        const int32_t width = frames->width;
        const int32_t count = static_cast<uint8_t>(TextureAsset_GetFrameCount(frames));
        const float time = body->world->clock.time;
        float wave;
        if (count > 1)
        {
            const float at = time * sheet->rippleSpeed;
            const int32_t frame = static_cast<int32_t>(at) % count;
            const float blend = WaveFraction(at);
            const int32_t texel = static_cast<int32_t>(static_cast<float>(width - 1) * phase) & (width - 1);
            const float next =
                static_cast<float>((Texture_SampleDxt1Color(sheet->rippleFrameBlocks[(frame + 1) % count], width, texel, 0) >> 8) &
                                   0xFF) *
                kByteScale;
            const float current =
                static_cast<float>((Texture_SampleDxt1Color(sheet->rippleFrameBlocks[frame], width, texel, 0) >> 8) & 0xFF) *
                kByteScale;
            wave = next * sheet->rippleHeight * blend + current * sheet->rippleHeight * (1.0f - blend);
        }
        else
        {
            const float at =
                (phase * kPhaseRate - time * sheet->rippleSpeed * kTimeRate + g_rippleFrameShift) * static_cast<float>(width - 1);
            wave = static_cast<float>(sheet->rippleTexels[static_cast<int32_t>(at) & (width - 1)]) * kByteScale * sheet->rippleHeight;
        }
        const float weight = ripples * phase;
        height = (1.0f - weight) * height + weight * wave;
    }

    const float maskScale = static_cast<float>(maskSize - 1);
    const int32_t hole = static_cast<int32_t>(maskScale * u) + static_cast<int32_t>(maskScale * v) * sheet->holeMaskStride;
    return (1.0f - static_cast<float>(sheet->holeMaskTexels[hole]) * kByteScale) * height;
}

// 0x82388E40. Eases in over currentEaseTime as a quarter wave, then falls off with the square of the time left.
float LevelWaterBody_GetCurrentStrength(const LevelWaterBody* body)
{
    constexpr float kThreeHalfPi = 4.712389f;
    if (!body->hasCurrent)
        return 0.0f;
    float strength = body->currentStrength;
    if (body->currentTime < body->currentEaseTime)
    {
        const float t = body->currentTime / body->currentEaseTime;
        strength = -std::sin(t * kThreeHalfPi) * t * strength;
    }
    const float left = body->currentTime / body->currentDuration;
    return -(left * left - 1.0f) * strength;
}

// 0x822593E0
Vec4 LevelWaterBody_GetCurrentPush(const LevelWaterBody* body, const float* point, float height)
{
    constexpr float kInner = 0.09765625f;  // flt_82109D74
    constexpr float kOuter = 0.18554688f;  // flt_82109D78
    constexpr float kRamp = 11.377778f;    // flt_82109D7C
    constexpr float kDebugPush = 10.0f;    // flt_821089C0
    const float left = body->currentTime / body->currentDuration;
    if (!body->hasCurrent || left <= 0.0f)
        return Vec4{0.0f, 0.0f, 0.0f, 0.0f};
    const float dx = point[0] - body->currentX;
    const float dz = point[2] - body->currentZ;
    const float distance = std::sqrt(dz * dz + dx * dx);
    const float closeness = 1.0f - distance / (body->currentRadius * left);
    if (closeness < kInner)
        return Vec4{0.0f, 0.0f, 0.0f, 0.0f};
    const float scale = (body->currentRadius / body->currentDuration) * (LevelWaterBody_GetCurrentStrength(body) / body->currentStrength);
    float push;
    if (closeness >= kOuter)
    {
        const float fall = 1.0f - (closeness - kOuter);
        push = fall * fall * scale;
    }
    else
    {
        push = (closeness - kInner) * scale * kRamp;
    }
    if (g_forcesFullCurrentPush)
        push = kDebugPush;
    const float perUnit = push / distance;
    const float up = point[1] < height ? height - point[1] : 0.0f;
    return Vec4{perUnit * dx, up, perUnit * dz, 0.0f};
}

// 0x821F4EF8
int32_t World_GetWaterAt(GameWorld* world, const Vec4* point, float* height, Vec4* down, Vec4* current,
                             LevelWaterHit* hit)
{
    LevelWater* const water = world->water;
    if (!LevelWater_GetHeight(water, &point->x, height, hit, 0))
    {
        *current = Vec4{0.0f, 0.0f, 0.0f, 0.0f};
        return 0;
    }
    *down = Vec4{0.0f, -1.0f, 0.0f, 0.0f}; // v69
    *current = water->bodyCount > 0 ? LevelWaterBody_GetCurrentPush(water->bodies[0], &point->x, *height)
                             : Vec4{0.0f, 0.0f, 0.0f, 0.0f};
    return 1;
}

// 0x82208340. A polynomial after reducing by pi; the CRT's sin and cos stand in.
void Math_SinCosReducedByPi(float angle, float* sinOut, float* cosOut)
{
    *sinOut = std::sin(angle);
    *cosOut = std::cos(angle);
}

// 0x829FBB38
void Quaternion_FromAxisAngle(const float* axis, float angle, Vec4* out)
{
    float s;
    Math_SinCosReducedByPi(angle * 0.5f, &s, &out->w);
    out->x = axis[0] * s;
    out->y = axis[1] * s;
    out->z = axis[2] * s;
}

// 0x825260C0
void Quaternion_DecompressAxisAngle(uint32_t packed, Vec4* out)
{
    uint8_t bytes[4];
    BitStream stream{0, 0, bytes, 4, bytes, 4};
    BitStream_WriteBits(&stream, packed, 32);
    stream.bitOffset = 0;
    stream.byteOffset = 0;
    const auto quantised = static_cast<uint32_t>(BitStream_ReadBitsChecked(&stream, 11));
    const double angle = (static_cast<double>(quantised) + 0.5) * 0.00048828125 * 3.141592741012573;
    float axis[3];
    BitStream_ReadCompressedAxis(&stream, axis);
    Quaternion_FromAxisAngle(axis, static_cast<float>(angle), out);
}

// 0x82385458. With mode bit 2 the layer's height takes the value too and bit 31 is cleared; then without bit 30 the
// body's layerEnabled entry is taken back from sheet, else cleared.
void LevelWater_SetLayerLevel(LevelWater* water, int32_t body, int32_t layer, float value, float value2, int32_t mode)
{
    if (water->bodyCount <= 0)
        return;
    LevelWaterBody* const entry = water->bodies[body];
    if (!entry)
        return;
    auto& layerState = entry->layers[layer];
    const uint32_t kept = layerState.flags & 0x3FFFFFFFu;
    const uint32_t disablesLayerFlag = (static_cast<uint32_t>(mode) << 29) & 0x40000000u;
    layerState.targetHeight = value;
    layerState.speed = value2;
    layerState.flags = disablesLayerFlag | (~static_cast<uint32_t>(mode) << 31) | kept;
    if (mode & 4)
    {
        layerState.height = value;
        layerState.flags = disablesLayerFlag | kept;
        if (disablesLayerFlag)
            entry->layerEnabled[layer] = 0;
        else
            entry->layerEnabled[layer] = layer ? entry->sheet->gridEnabled : entry->sheet->sheetEnabled;
    }
    const int32_t index = entry->sheet ? entry->sheet->index : -1;
    GameWorld* const world =
        water->world ? water->world : (g_currentWorldSlot ? g_currentWorldSlot->world : nullptr);
    LevelScript* const script = world && world->level ? &world->level->script : nullptr;
    LevelScript_RecordWaterLayer(script, index, layer, value, value2, mode);
}

// 0x823853C0. The body whose sheet names the sheets entry, or -1.
int32_t LevelWater_FindBodyForSheet(const LevelWater* water, int32_t entry)
{
    if (entry >= static_cast<int32_t>(Array_Count(water->sheets)) || entry < 0)
        return -1;
    for (int32_t i = 0; i < water->bodyCount; ++i)
    {
        const LevelWaterBody* const body = water->bodies[i];
        if (body && (body->sheet ? body->sheet->index : -1) == entry)
            return i;
    }
    return -1;
}

// 0x82385200. Before there are bodies the record waits in pendingLevels; record word 0 picks body 0's layer 0, else
// word 1 is the body and the layer is 1. Words 2, 3 and 6 give the mode bits LevelWater_SetLayerLevel takes.
void LevelWater_ApplyLevelRecord(LevelWater* water, const uint32_t* record)
{
    if (water->bodyCount == 0)
    {
        std::memcpy(Array_Push(&water->pendingLevels), record, 0x1C);
        return;
    }
    int32_t index = 0;
    if (record[0] == 0)
    {
        index = static_cast<int32_t>(record[1]);
        if (index < 0)
            return;
    }
    if (index >= water->bodyCount)
        return;
    const int32_t layer = record[0] == 0 ? 1 : 0;
    uint32_t mode = record[2] == 0 ? 1u : 0u;
    if (record[6])
        mode |= 4;
    if (record[3])
        mode |= 2;
    float value;
    float value2;
    std::memcpy(&value, &record[4], sizeof(value));
    std::memcpy(&value2, &record[5], sizeof(value2));
    LevelWaterBody* const body = water->bodies[index];
    auto& layerState = body->layers[layer];
    layerState.targetHeight = value;
    layerState.speed = value2;
    layerState.flags = ((mode << 29) & 0x40000000u) | (~mode << 31) | (layerState.flags & 0x3FFFFFFFu);
    if (!(mode & 4))
        return;
    layerState.height = value;
    layerState.flags &= 0x7FFFFFFFu;
    if (layerState.flags & 0x40000000u)
        body->layerEnabled[layer] = 0;
    else
        body->layerEnabled[layer] = layer ? body->sheet->gridEnabled : body->sheet->sheetEnabled;
}
