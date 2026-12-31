#include <algorithm>
#include <cmath>
#include <iterator>

#include "core/math.h"
#include "libraries/havok.h"
#include "physics/ufloat8.h"

// Havok's transforms keep their columns in Matrix44's r: r[0] to r[2] the rotation's, r[3] the translation.

namespace
{
using physics::kUFloat8;

Vec4 Rotate(const Matrix44& m, const Vec4& v)
{
    return Vec4{m.r[0].x * v.x + m.r[1].x * v.y + m.r[2].x * v.z, m.r[0].y * v.x + m.r[1].y * v.y + m.r[2].y * v.z,
                m.r[0].z * v.x + m.r[1].z * v.y + m.r[2].z * v.z, m.r[0].w * v.x + m.r[1].w * v.y + m.r[2].w * v.z};
}

Vec4 RotateInverse(const Matrix44& m, const Vec4& v)
{
    return Vec4{m.r[0].x * v.x + m.r[0].y * v.y + m.r[0].z * v.z, m.r[1].x * v.x + m.r[1].y * v.y + m.r[1].z * v.z,
                m.r[2].x * v.x + m.r[2].y * v.y + m.r[2].z * v.z, 0.0f};
}

Vec4 Add(const Vec4& a, const Vec4& b)
{
    return Vec4{a.x + b.x, a.y + b.y, a.z + b.z, a.w + b.w};
}

Vec4 Subtract(const Vec4& a, const Vec4& b)
{
    return Vec4{a.x - b.x, a.y - b.y, a.z - b.z, a.w - b.w};
}

float Dot(const Vec4& a, const Vec4& b)
{
    return a.x * b.x + a.y * b.y + a.z * b.z;
}

Vec4 Cross(const Vec4& a, const Vec4& b)
{
    return Vec4{a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x, 0.0f};
}

Vec4 Scale(const Vec4& v, float s)
{
    return Vec4{v.x * s, v.y * s, v.z * s, v.w * s};
}
} // namespace

// 0x8291BC20
void hkVector4_setTransformedPos(Vec4* out, const Matrix44* transform, const Vec4* point)
{
    *out = Add(Rotate(*transform, *point), transform->r[3]);
}

// 0x8291BC68
void hkVector4_setTransformedInversePos(Vec4* out, const Matrix44* transform, const Vec4* point)
{
    *out = RotateInverse(*transform, Subtract(*point, transform->r[3]));
}

// 0x8291BCB8
void hkVector4_setRotatedDir(Vec4* out, const Matrix44* rotation, const Vec4* direction)
{
    *out = Rotate(*rotation, *direction);
}

// 0x8291BCF0, the same code over an hkMatrix3.
void hkVector4_setMulMatrix3(Vec4* out, const Matrix44* matrix, const Vec4* v)
{
    *out = Rotate(*matrix, *v);
}

// 0x8291CD70. The two largest components trade places, one negated.
void hkVector4_setPerpendicularNormalized(Vec4* out, const Vec4* v)
{
    const float in[3] = {v->x, v->y, v->z};
    int smaller = 0;
    int first = 1;
    int second = 2;
    float least = std::fabs(in[0]);
    if (std::fabs(in[1]) < least)
    {
        first = 0;
        smaller = 1;
        least = std::fabs(in[1]);
    }
    if (std::fabs(in[2]) < least)
        second = smaller;
    float turned[3] = {};
    turned[first] = in[second];
    turned[second] = -in[first];
    const float scale = 1.0f / std::sqrt(turned[0] * turned[0] + turned[1] * turned[1] + turned[2] * turned[2]);
    *out = Vec4{turned[0] * scale, turned[1] * scale, turned[2] * scale, 0.0f};
}

// 0x8291BE30. The first value that isn't below it.
void hkUFloat8_assignFloat(uint8_t* out, const float* value)
{
    const float* const at = std::lower_bound(std::begin(kUFloat8), std::end(kUFloat8), *value);
    *out = static_cast<uint8_t>(std::min<ptrdiff_t>(at - kUFloat8, 255));
}

float HavokUFloat8_Value(uint8_t value)
{
    return kUFloat8[value];
}

// 0x8291C8A8
void hkQuaternion_setAxisAngle(Vec4* out, const Vec4* axis, float angle)
{
    const float sine = std::sin(angle * 0.5f);
    *out = Vec4{axis->x * sine, axis->y * sine, axis->z * sine, std::cos(angle * 0.5f)};
}

// 0x8291CBA8
void hkQuaternion_setFromRotation(Vec4* out, const Matrix44* rotation)
{
    const Vec4& a = rotation->r[0];
    const Vec4& b = rotation->r[1];
    const Vec4& c = rotation->r[2];
    const float trace = a.x + b.y + c.z;
    if (trace > 0.0f)
    {
        const float s = std::sqrt(trace + 1.0f);
        const float t = 0.5f / s;
        *out = Vec4{(b.z - c.y) * t, (c.x - a.z) * t, (a.y - b.x) * t, s * 0.5f};
    }
    else if (a.x >= b.y && a.x >= c.z)
    {
        const float s = std::sqrt(a.x - b.y - c.z + 1.0f);
        const float t = 0.5f / s;
        *out = Vec4{s * 0.5f, (a.y + b.x) * t, (a.z + c.x) * t, (b.z - c.y) * t};
    }
    else if (b.y >= c.z)
    {
        const float s = std::sqrt(b.y - c.z - a.x + 1.0f);
        const float t = 0.5f / s;
        *out = Vec4{(a.y + b.x) * t, s * 0.5f, (b.z + c.y) * t, (c.x - a.z) * t};
    }
    else
    {
        const float s = std::sqrt(c.z - a.x - b.y + 1.0f);
        const float t = 0.5f / s;
        *out = Vec4{(a.z + c.x) * t, (b.z + c.y) * t, s * 0.5f, (a.y - b.x) * t};
    }
}

// 0x8291D1A8
void hkRotation_setFromQuaternion(Matrix44* out, const Vec4* quaternion)
{
    const Matrix44 rotation = Matrix44_RotationQuaternion(*quaternion);
    out->r[0] = rotation.r[0];
    out->r[1] = rotation.r[1];
    out->r[2] = rotation.r[2];
}

// 0x8291D4B8
void Transform_CopyOutSetHomogeneousW(const Matrix44* in, Matrix44* out)
{
    *out = *in;
    out->r[0].w = 0.0f;
    out->r[1].w = 0.0f;
    out->r[2].w = 0.0f;
    out->r[3].w = 1.0f;
}

// 0x8291D508
void Transform_CopyInSetHomogeneousW(Matrix44* out, const Matrix44* transform)
{
    Transform_CopyOutSetHomogeneousW(transform, out);
}

// 0x8291D650
void hkTransform_setInverse(Matrix44* out, const Matrix44* transform)
{
    const Matrix44 in = *transform;
    out->r[0] = Vec4{in.r[0].x, in.r[1].x, in.r[2].x, 0.0f};
    out->r[1] = Vec4{in.r[0].y, in.r[1].y, in.r[2].y, 0.0f};
    out->r[2] = Vec4{in.r[0].z, in.r[1].z, in.r[2].z, 0.0f};
    const Vec4 back = RotateInverse(in, in.r[3]);
    out->r[3] = Vec4{-back.x, -back.y, -back.z, 1.0f};
}

// 0x8291D6D0
void hkTransform_setMul(Matrix44* out, const Matrix44* a, const Matrix44* b)
{
    const Matrix44 left = *a;
    const Matrix44 right = *b;
    for (int i = 0; i < 4; ++i)
        out->r[i] = Rotate(left, right.r[i]);
    out->r[3] = Add(out->r[3], left.r[3]);
}

// 0x8291D788
void hkTransform_setMulInverseMul(Matrix44* out, const Matrix44* a, const Matrix44* b)
{
    Matrix44 inverse;
    hkTransform_setInverse(&inverse, a);
    hkTransform_setMul(out, &inverse, b);
}

// 0x8291ED70
void hkMatrix3_setCrossSkewSymmetric(Matrix44* out, const Vec4* v)
{
    const Vec4 in = *v;
    out->r[0] = Vec4{0.0f, in.z, -in.y, 0.0f};
    out->r[1] = Vec4{-in.z, 0.0f, in.x, 0.0f};
    out->r[2] = Vec4{in.y, -in.x, 0.0f, 0.0f};
}

// 0x8291EE00. 1 and nothing done when the determinant is no more than the epsilon cubed.
int32_t hkMatrix3_invert(Matrix44* matrix, float epsilon)
{
    const Matrix44 in = *matrix;
    const Vec4 a = Cross(in.r[1], in.r[2]);
    const float determinant = Dot(in.r[0], a);
    if (std::fabs(determinant) <= epsilon * epsilon * epsilon)
        return 1;
    const float scale = 1.0f / determinant;
    const Vec4 b = Cross(in.r[2], in.r[0]);
    const Vec4 c = Cross(in.r[0], in.r[1]);
    matrix->r[0] = Vec4{a.x * scale, b.x * scale, c.x * scale, 0.0f};
    matrix->r[1] = Vec4{a.y * scale, b.y * scale, c.y * scale, 0.0f};
    matrix->r[2] = Vec4{a.z * scale, b.z * scale, c.z * scale, 0.0f};
    return 0;
}

// 0x8291EFF0
void hkMatrix3_add(Vec4* matrix, const Vec4* other)
{
    for (int i = 0; i < 3; ++i)
        matrix[i] = Add(matrix[i], other[i]);
}

// 0x8291F038
void hkMatrix3_sub(Matrix44* matrix, const Matrix44* other)
{
    for (int i = 0; i < 3; ++i)
        matrix->r[i] = Subtract(matrix->r[i], other->r[i]);
}

// 0x8291F080
void hkMatrix3_mulColumnsComponentwise(Vec4* matrix, const Vec4* scale)
{
    const Vec4 s = *scale;
    for (int i = 0; i < 3; ++i)
        matrix[i] = Vec4{matrix[i].x * s.x, matrix[i].y * s.y, matrix[i].z * s.z, matrix[i].w * s.w};
}

// 0x8291F118
void hkMatrix3_setMul(Matrix44* out, const Matrix44* a, const Matrix44* b)
{
    const Matrix44 left = *a;
    const Matrix44 right = *b;
    for (int i = 0; i < 3; ++i)
        out->r[i] = Rotate(left, right.r[i]);
}

// 0x8291F278. The transform's rotation, the matrix, then the rotation's inverse.
void hkMatrix3_changeBasis(Vec4* matrix, const Matrix44* transform)
{
    const Matrix44 rotation = *transform;
    const Matrix44 inverse{{Vec4{rotation.r[0].x, rotation.r[1].x, rotation.r[2].x, 0.0f},
                            Vec4{rotation.r[0].y, rotation.r[1].y, rotation.r[2].y, 0.0f},
                            Vec4{rotation.r[0].z, rotation.r[1].z, rotation.r[2].z, 0.0f}, Vec4{}}};
    Matrix44 out{{matrix[0], matrix[1], matrix[2], Vec4{}}};
    hkMatrix3_setMul(&out, &out, &inverse);
    hkMatrix3_setMul(&out, &rotation, &out);
    for (int i = 0; i < 3; ++i)
        matrix[i] = out.r[i];
}

// 0x829D40F0. Nothing's filled in for a sphere without a radius or a mass.
void hkpInertiaTensorComputer_computeSphere(float radius, float mass, HavokMassProperties* out)
{
    if (mass <= 0.0f || radius <= 0.0f)
        return;
    const float inertia = radius * radius * mass * 0.4f;
    out->inertiaTensor[0] = Vec4{inertia, 0.0f, 0.0f, 0.0f};
    out->inertiaTensor[1] = Vec4{0.0f, inertia, 0.0f, 0.0f};
    out->inertiaTensor[2] = Vec4{0.0f, 0.0f, inertia, 0.0f};
    out->centerOfMass = Vec4{};
    out->volume = radius * radius * radius * 4.1887903f;
    out->mass = mass;
}

// 0x829D67F8. A cylinder and two half spheres, the mass shared by volume; the Xbox adds the three parts' tensors up.
void hkpInertiaTensorComputer_computeCapsule(const Vec4* vertexA, const Vec4* vertexB, float radius, float mass, HavokMassProperties* out)
{
    if (mass <= 0.0f || radius <= 0.0f)
        return;
    const Vec4 along = Subtract(*vertexB, *vertexA);
    const float length = std::sqrt(Dot(along, along));
    const Vec4 axis = length > 0.0f ? Scale(along, 1.0f / length) : Vec4{0.0f, 0.0f, 1.0f, 0.0f};
    const float square = radius * radius;
    const float middleVolume = length * square * 3.1415927f;
    const float endVolume = square * radius * 4.1887903f;
    const float middle = mass * middleVolume / (middleVolume + endVolume);
    const float ends = mass * endVolume / (middleVolume + endVolume);

    const float spin = middle * square * 0.5f + ends * square * 0.4f;
    const float tilt = middle * (length * length / 12.0f + square * 0.25f) +
                       ends * (square * 0.4f + length * length * 0.25f + length * radius * 0.375f);
    const float difference = spin - tilt;
    out->inertiaTensor[0] = Vec4{tilt + axis.x * axis.x * difference, axis.x * axis.y * difference,
                                 axis.x * axis.z * difference, 0.0f};
    out->inertiaTensor[1] = Vec4{axis.x * axis.y * difference, tilt + axis.y * axis.y * difference,
                                 axis.y * axis.z * difference, 0.0f};
    out->inertiaTensor[2] = Vec4{axis.x * axis.z * difference, axis.y * axis.z * difference,
                                 tilt + axis.z * axis.z * difference, 0.0f};
    out->centerOfMass = Scale(Add(*vertexA, *vertexB), 0.5f);
    out->volume = middleVolume + endVolume;
    out->mass = mass;
}
