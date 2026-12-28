#pragma once

#include <cmath>

#ifdef __clang__
// The game's files have some at other addresses than their alignment allows. Clang's -fmax-type-align makes that work,
// but only for a type whose alignment comes from what's in it.
struct Vec4
{
    float x, y, z, w;
    __int128 alignment[0];
};
#else
struct alignas(16) Vec4
{
    float x, y, z, w;
};
#endif
static_assert(sizeof(Vec4) == 16 && alignof(Vec4) == 16);

// XMMATRIX: four rows.
struct Matrix44
{
    Vec4 r[4];
};

// The inlined XMMatrixScaling.
inline Matrix44 Matrix44_Scaling(float x, float y, float z)
{
    return Matrix44{{{x, 0.0f, 0.0f, 0.0f}, {0.0f, y, 0.0f, 0.0f}, {0.0f, 0.0f, z, 0.0f}, {0.0f, 0.0f, 0.0f, 1.0f}}};
}

// The inlined XMMatrixTranspose.
inline Matrix44 Matrix44_Transpose(const Matrix44& m)
{
    return Matrix44{{{m.r[0].x, m.r[1].x, m.r[2].x, m.r[3].x},
                     {m.r[0].y, m.r[1].y, m.r[2].y, m.r[3].y},
                     {m.r[0].z, m.r[1].z, m.r[2].z, m.r[3].z},
                     {m.r[0].w, m.r[1].w, m.r[2].w, m.r[3].w}}};
}

// The inlined XMMatrixMultiply: row vectors, so a is applied first.
inline Matrix44 Matrix44_Multiply(const Matrix44& a, const Matrix44& b)
{
    Matrix44 out;
    for (int i = 0; i < 4; ++i)
    {
        const Vec4& row = a.r[i];
        out.r[i] = Vec4{row.x * b.r[0].x + row.y * b.r[1].x + row.z * b.r[2].x + row.w * b.r[3].x,
                        row.x * b.r[0].y + row.y * b.r[1].y + row.z * b.r[2].y + row.w * b.r[3].y,
                        row.x * b.r[0].z + row.y * b.r[1].z + row.z * b.r[2].z + row.w * b.r[3].z,
                        row.x * b.r[0].w + row.y * b.r[1].w + row.z * b.r[2].w + row.w * b.r[3].w};
    }
    return out;
}

// The inlined XMMatrixRotationQuaternion.
inline Matrix44 Matrix44_RotationQuaternion(const Vec4& q)
{
    const float x2 = q.x + q.x;
    const float y2 = q.y + q.y;
    const float z2 = q.z + q.z;
    return Matrix44{{{1.0f - q.y * y2 - q.z * z2, q.x * y2 + q.w * z2, q.x * z2 - q.w * y2, 0.0f},
                     {q.x * y2 - q.w * z2, 1.0f - q.x * x2 - q.z * z2, q.y * z2 + q.w * x2, 0.0f},
                     {q.x * z2 + q.w * y2, q.y * z2 - q.w * x2, 1.0f - q.x * x2 - q.y * y2, 0.0f},
                     {0.0f, 0.0f, 0.0f, 1.0f}}};
}

// The inlined XMMatrixRotationNormal, from the turn's sine and cosine about the unit axis.
inline Matrix44 Matrix44_RotationNormal(const Vec4& n, float sine, float cosine)
{
    const float t = 1.0f - cosine;
    return Matrix44{{{n.x * n.x * t + cosine, n.x * n.y * t + n.z * sine, n.x * n.z * t - n.y * sine, 0.0f},
                     {n.x * n.y * t - n.z * sine, n.y * n.y * t + cosine, n.y * n.z * t + n.x * sine, 0.0f},
                     {n.x * n.z * t + n.y * sine, n.y * n.z * t - n.x * sine, n.z * n.z * t + cosine, 0.0f},
                     {0.0f, 0.0f, 0.0f, 1.0f}}};
}

// The inlined XMVector3TransformNormal: x, y and z through the first three rows.
inline Vec4 Vec3_TransformNormal(const Vec4& v, const Matrix44& m)
{
    return Vec4{v.x * m.r[0].x + v.y * m.r[1].x + v.z * m.r[2].x, v.x * m.r[0].y + v.y * m.r[1].y + v.z * m.r[2].y,
                v.x * m.r[0].z + v.y * m.r[1].z + v.z * m.r[2].z, v.x * m.r[0].w + v.y * m.r[1].w + v.z * m.r[2].w};
}

float Math_PowFast(float base, float exponent); // 0x821DF460
float Math_FastLog2(float x);                   // 0x822111D0
const Matrix44* Matrix4_GetIdentity();          // 0x821DE328
Matrix44 Matrix_Inverse(const Matrix44& m);     // 0x82218650, XMMatrixInverse
Matrix44 Common_util_821DF0D0(const Vec4& eye, const Vec4& direction, const Vec4& up); // 0x821DF0D0, XMMatrixLookToLH
void Common_util_82209700(float* sinOut, float* cosOut, float angle); // 0x82209700, a series sin and cos
Matrix44* Matrix_Rotation(Matrix44* out, float angle);                // 0x823682E0, XMMatrixRotationX
void Matrix_Rotation_wrapper(Matrix44* out, float angle);             // 0x82368280
Matrix44* Matrix_util(Matrix44* out, float angle);                    // 0x8225D5F0, XMMatrixRotationY
void WarpPadEffect_util(Matrix44* out, float angle);                  // 0x8225FD18
Matrix44* Common_util_82209868(Matrix44* out, float angle);           // 0x82209868, XMMatrixRotationZ
Matrix44* FallingSquaresEffect_util(Matrix44* out, const Vec4& axis, float angle); // 0x822095A8, XMMatrixRotationAxis
void Matrix4_MultiplyUnaligned(float* out, const float* a, const float* b);        // 0x821D1618
void Matrix4_Transpose(float* out, const float* m);                                // 0x82270BF8
void Math_SeriesSinCos(float y, float* sinOut, float* cosOut);        // the series, for y already in [-pi, pi]
float Math_AtanFast(float x);                                         // 0x821E4478

// 0x821E4468
inline float* Vector3_Set(float* v, float x, float y, float z)
{
    v[0] = x;
    v[1] = y;
    v[2] = z;
    return v;
}

// 0x8225CE60
inline float* Vector3_Zero(float* v)
{
    v[0] = 0.0f;
    v[1] = 0.0f;
    v[2] = 0.0f;
    return v;
}

inline void Vector3_Store(float* out, const Vec4& v)
{
    out[0] = v.x;
    out[1] = v.y;
    out[2] = v.z;
}

// The inlined vector normalize: a zero vector stays zero. The Xbox refines a reciprocal square root estimate once.
inline Vec4 Vec3_Normalize(const Vec4& v)
{
    const float lengthSq = v.x * v.x + v.y * v.y + v.z * v.z;
    if (lengthSq == 0.0f)
        return Vec4{0.0f, 0.0f, 0.0f, 0.0f};
    const float scale = 1.0f / std::sqrt(lengthSq);
    return Vec4{v.x * scale, v.y * scale, v.z * scale, v.w * scale};
}

// The inlined vector cross product; its w (a.w * b.w less itself) is taken as 0.
inline Vec4 Vec3_Cross(const Vec4& a, const Vec4& b)
{
    return Vec4{a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x, 0.0f};
}

inline Vec4 Quat_Multiply(const Vec4& a, const Vec4& b)
{
    return Vec4{a.w * b.x + a.x * b.w + a.y * b.z - a.z * b.y, a.w * b.y - a.x * b.z + a.y * b.w + a.z * b.x,
                a.w * b.z + a.x * b.y - a.y * b.x + a.z * b.w, a.w * b.w - a.x * b.x - a.y * b.y - a.z * b.z};
}

// The inlined XMQuaternionRotationRollPitchYawFromVector: angles x pitch, y yaw, z roll.
inline Vec4 Quat_FromEuler(const float* angles)
{
    const float sp = std::sin(angles[0] * 0.5f), cp = std::cos(angles[0] * 0.5f);
    const float sy = std::sin(angles[1] * 0.5f), cy = std::cos(angles[1] * 0.5f);
    const float sr = std::sin(angles[2] * 0.5f), cr = std::cos(angles[2] * 0.5f);
    return Vec4{sp * cy * cr + cp * sy * sr, cp * sy * cr - sp * cy * sr, cp * cy * sr - sp * sy * cr,
                cp * cy * cr + sp * sy * sr};
}

// The inlined XMQuaternionNormalize: a zero quaternion stays zero.
inline Vec4 Quat_Normalize(const Vec4& q)
{
    const float lengthSq = q.x * q.x + q.y * q.y + q.z * q.z + q.w * q.w;
    if (lengthSq == 0.0f)
        return Vec4{0.0f, 0.0f, 0.0f, 0.0f};
    const float scale = 1.0f / std::sqrt(lengthSq);
    return Vec4{q.x * scale, q.y * scale, q.z * scale, q.w * scale};
}

// The inlined XMQuaternionRotationMatrix: from the largest of the four squared components, which comes out positive.
inline Vec4 Quat_FromMatrix(const Matrix44& m)
{
    const float m00 = m.r[0].x, m01 = m.r[0].y, m02 = m.r[0].z;
    const float m10 = m.r[1].x, m11 = m.r[1].y, m12 = m.r[1].z;
    const float m20 = m.r[2].x, m21 = m.r[2].y, m22 = m.r[2].z;
    const float xx = 1.0f + m00 - m11 - m22;
    const float yy = 1.0f - m00 + m11 - m22;
    const float zz = 1.0f - m00 - m11 + m22;
    const float ww = 1.0f + m00 + m11 + m22;
    if (ww >= xx && ww >= yy && ww >= zz)
    {
        const float w = 0.5f * std::sqrt(ww);
        const float f = 0.25f / w;
        return Vec4{(m12 - m21) * f, (m20 - m02) * f, (m01 - m10) * f, w};
    }
    if (xx >= yy && xx >= zz)
    {
        const float x = 0.5f * std::sqrt(xx);
        const float f = 0.25f / x;
        return Vec4{x, (m01 + m10) * f, (m02 + m20) * f, (m12 - m21) * f};
    }
    if (yy >= zz)
    {
        const float y = 0.5f * std::sqrt(yy);
        const float f = 0.25f / y;
        return Vec4{(m01 + m10) * f, y, (m12 + m21) * f, (m20 - m02) * f};
    }
    const float z = 0.5f * std::sqrt(zz);
    const float f = 0.25f / z;
    return Vec4{(m02 + m20) * f, (m12 + m21) * f, z, (m01 - m10) * f};
}

// XMVectorCatmullRom (the XDK's, replaced natively): from p1 at t 0 to p2 at t 1.
inline Vec4 Vec4_CatmullRom(const Vec4& p0, const Vec4& p1, const Vec4& p2, const Vec4& p3, float t)
{
    const float t2 = t * t;
    const float t3 = t2 * t;
    const float w0 = -0.5f * t3 + t2 - 0.5f * t;
    const float w1 = 1.5f * t3 - 2.5f * t2 + 1.0f;
    const float w2 = -1.5f * t3 + 2.0f * t2 + 0.5f * t;
    const float w3 = 0.5f * t3 - 0.5f * t2;
    return Vec4{w0 * p0.x + w1 * p1.x + w2 * p2.x + w3 * p3.x, w0 * p0.y + w1 * p1.y + w2 * p2.y + w3 * p3.y,
                w0 * p0.z + w1 * p1.z + w2 * p2.z + w3 * p3.z, w0 * p0.w + w1 * p1.w + w2 * p2.w + w3 * p3.w};
}

// The inlined XMQuaternionSlerp; a turn within 2^-16 of none is blended straight. XMVectorATan2 and XMVectorSin are
// the XDK's, replaced natively.
inline Vec4 Quat_Slerp(const Vec4& q0, const Vec4& q1, float t)
{
    constexpr float kOneMinusEpsilon = 1.0f - 1.0f / 65536.0f;
    float cosOmega = q0.x * q1.x + q0.y * q1.y + q0.z * q1.z + q0.w * q1.w;
    const bool flip = cosOmega < 0.0f;
    if (flip)
        cosOmega = -cosOmega;
    float s0 = 1.0f - t;
    float s1 = t;
    if (cosOmega < kOneMinusEpsilon)
    {
        const float sinOmega = std::sqrt(1.0f - cosOmega * cosOmega);
        const float omega = std::atan2(sinOmega, cosOmega);
        const float inverse = 1.0f / sinOmega;
        s0 = std::sin(s0 * omega) * inverse;
        s1 = std::sin(s1 * omega) * inverse;
    }
    if (flip)
        s1 = -s1;
    return Vec4{q0.x * s0 + q1.x * s1, q0.y * s0 + q1.y * s1, q0.z * s0 + q1.z * s1, q0.w * s0 + q1.w * s1};
}

// The inlined rotation of a direction by a unit quaternion: q * v * conjugate(q).
inline Vec4 Quat_Rotate(const Vec4& q, const Vec4& v)
{
    const Vec4 conjugate{-q.x, -q.y, -q.z, q.w};
    const Vec4 r = Quat_Multiply(Quat_Multiply(q, Vec4{v.x, v.y, v.z, 0.0f}), conjugate);
    return Vec4{r.x, r.y, r.z, 0.0f};
}
