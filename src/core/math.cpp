#include "core/math.h"

#include <bit>
#include <cstdint>
#include <cstring>

// 0x821DE328. The identity, built on first use.
const Matrix44* Matrix4_GetIdentity()
{
    static const Matrix44 identity = Matrix44_Scaling(1.0f, 1.0f, 1.0f);
    return &identity;
}

// 0x821DF460. A polynomial log2 of the base, times the exponent, then a polynomial exp2 of the fraction.
float Math_PowFast(float base, float exponent)
{
    if (base == 0.0f)
        return exponent == 0.0f ? 1.0f : 0.0f;

    const uint32_t bits = std::bit_cast<uint32_t>(base);
    const float mantissa = std::bit_cast<float>((bits & 0x7FFFFFu) | 0x3F800000u) - 1.0f;
    const int16_t exponentBits = static_cast<int16_t>(((bits >> 23) & 0xFF) - 127);

    float log2 = std::fmaf(-mantissa, 0.0088746967f, 0.050277509f);
    log2 = std::fmaf(log2, mantissa, -0.13453425f);
    log2 = std::fmaf(log2, mantissa, 0.23923166f);
    log2 = std::fmaf(log2, mantissa, -0.34599602f);
    log2 = std::fmaf(log2, mantissa, 0.47832355f);
    log2 = std::fmaf(log2, mantissa, -0.72111464f);
    log2 = std::fmaf(log2, mantissa, 1.4426868f);
    log2 = std::fmaf(log2, mantissa, 4.886358e-8f);
    const float power = (log2 + static_cast<float>(exponentBits)) * exponent;

    const int16_t whole = static_cast<int16_t>(static_cast<int32_t>(power));
    const float fraction = power - static_cast<float>(whole);
    float result = 1.0f;
    if (fraction != 0.0f)
    {
        result = std::fmaf(fraction, 0.0018951073f, 0.0089462148f);
        result = std::fmaf(result, fraction, 0.055863284f);
        result = std::fmaf(result, fraction, 0.24014077f);
        result = std::fmaf(result, fraction, 0.69315463f);
        result = std::fmaf(result, fraction, 0.99999988f);
    }
    if ((bits & 0x80000000u) && (static_cast<int32_t>(exponent) & 1))
        result = -result;
    return std::bit_cast<float>(std::bit_cast<uint32_t>(result) + (static_cast<uint32_t>(whole) << 23));
}

// 0x822111D0. Math_PowFast's polynomial log2 on its own; -FLT_MAX for x of 0 or less.
float Math_FastLog2(float x)
{
    if (!(x > 0.0f))
        return -3.4028235e38f;

    const uint32_t bits = std::bit_cast<uint32_t>(x);
    const float mantissa = std::bit_cast<float>((bits & 0x7FFFFFu) | 0x3F800000u) - 1.0f;
    const int16_t exponentBits = static_cast<int16_t>(((bits >> 23) & 0xFF) - 127);

    float log2 = std::fmaf(-mantissa, 0.0088746967f, 0.050277509f);
    log2 = std::fmaf(log2, mantissa, -0.13453425f);
    log2 = std::fmaf(log2, mantissa, 0.23923166f);
    log2 = std::fmaf(log2, mantissa, -0.34599602f);
    log2 = std::fmaf(log2, mantissa, 0.47832355f);
    log2 = std::fmaf(log2, mantissa, -0.72111464f);
    log2 = std::fmaf(log2, mantissa, 1.4426868f);
    log2 = std::fmaf(log2, mantissa, 4.886358e-8f);
    return log2 + static_cast<float>(exponentBits);
}

// 0x82218650. XMMatrixInverse: the adjugate over the determinant.
Matrix44 Matrix_Inverse(const Matrix44& matrix)
{
    const float m[16] = {matrix.r[0].x, matrix.r[0].y, matrix.r[0].z, matrix.r[0].w,
                         matrix.r[1].x, matrix.r[1].y, matrix.r[1].z, matrix.r[1].w,
                         matrix.r[2].x, matrix.r[2].y, matrix.r[2].z, matrix.r[2].w,
                         matrix.r[3].x, matrix.r[3].y, matrix.r[3].z, matrix.r[3].w};
    float inv[16];
    inv[0] = m[5] * m[10] * m[15] - m[5] * m[11] * m[14] - m[9] * m[6] * m[15] + m[9] * m[7] * m[14] +
             m[13] * m[6] * m[11] - m[13] * m[7] * m[10];
    inv[4] = -m[4] * m[10] * m[15] + m[4] * m[11] * m[14] + m[8] * m[6] * m[15] - m[8] * m[7] * m[14] -
             m[12] * m[6] * m[11] + m[12] * m[7] * m[10];
    inv[8] = m[4] * m[9] * m[15] - m[4] * m[11] * m[13] - m[8] * m[5] * m[15] + m[8] * m[7] * m[13] +
             m[12] * m[5] * m[11] - m[12] * m[7] * m[9];
    inv[12] = -m[4] * m[9] * m[14] + m[4] * m[10] * m[13] + m[8] * m[5] * m[14] - m[8] * m[6] * m[13] -
              m[12] * m[5] * m[10] + m[12] * m[6] * m[9];
    inv[1] = -m[1] * m[10] * m[15] + m[1] * m[11] * m[14] + m[9] * m[2] * m[15] - m[9] * m[3] * m[14] -
             m[13] * m[2] * m[11] + m[13] * m[3] * m[10];
    inv[5] = m[0] * m[10] * m[15] - m[0] * m[11] * m[14] - m[8] * m[2] * m[15] + m[8] * m[3] * m[14] +
             m[12] * m[2] * m[11] - m[12] * m[3] * m[10];
    inv[9] = -m[0] * m[9] * m[15] + m[0] * m[11] * m[13] + m[8] * m[1] * m[15] - m[8] * m[3] * m[13] -
             m[12] * m[1] * m[11] + m[12] * m[3] * m[9];
    inv[13] = m[0] * m[9] * m[14] - m[0] * m[10] * m[13] - m[8] * m[1] * m[14] + m[8] * m[2] * m[13] +
              m[12] * m[1] * m[10] - m[12] * m[2] * m[9];
    inv[2] = m[1] * m[6] * m[15] - m[1] * m[7] * m[14] - m[5] * m[2] * m[15] + m[5] * m[3] * m[14] +
             m[13] * m[2] * m[7] - m[13] * m[3] * m[6];
    inv[6] = -m[0] * m[6] * m[15] + m[0] * m[7] * m[14] + m[4] * m[2] * m[15] - m[4] * m[3] * m[14] -
             m[12] * m[2] * m[7] + m[12] * m[3] * m[6];
    inv[10] = m[0] * m[5] * m[15] - m[0] * m[7] * m[13] - m[4] * m[1] * m[15] + m[4] * m[3] * m[13] +
              m[12] * m[1] * m[7] - m[12] * m[3] * m[5];
    inv[14] = -m[0] * m[5] * m[14] + m[0] * m[6] * m[13] + m[4] * m[1] * m[14] - m[4] * m[2] * m[13] -
              m[12] * m[1] * m[6] + m[12] * m[2] * m[5];
    inv[3] = -m[1] * m[6] * m[11] + m[1] * m[7] * m[10] + m[5] * m[2] * m[11] - m[5] * m[3] * m[10] -
             m[9] * m[2] * m[7] + m[9] * m[3] * m[6];
    inv[7] = m[0] * m[6] * m[11] - m[0] * m[7] * m[10] - m[4] * m[2] * m[11] + m[4] * m[3] * m[10] +
             m[8] * m[2] * m[7] - m[8] * m[3] * m[6];
    inv[11] = -m[0] * m[5] * m[11] + m[0] * m[7] * m[9] + m[4] * m[1] * m[11] - m[4] * m[3] * m[9] -
              m[8] * m[1] * m[7] + m[8] * m[3] * m[5];
    inv[15] = m[0] * m[5] * m[10] - m[0] * m[6] * m[9] - m[4] * m[1] * m[10] + m[4] * m[2] * m[9] +
              m[8] * m[1] * m[6] - m[8] * m[2] * m[5];

    const float scale = 1.0f / (m[0] * inv[0] + m[1] * inv[4] + m[2] * inv[8] + m[3] * inv[12]);
    Matrix44 out;
    for (int i = 0; i < 4; ++i)
        out.r[i] = Vec4{inv[i * 4] * scale, inv[i * 4 + 1] * scale, inv[i * 4 + 2] * scale, inv[i * 4 + 3] * scale};
    return out;
}

namespace
{
Vec4 Cross3(const Vec4& a, const Vec4& b)
{
    return Vec4{a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x, 0.0f};
}

float Dot3(const Vec4& a, const Vec4& b)
{
    return a.x * b.x + a.y * b.y + a.z * b.z;
}
} // namespace

// 0x821DF0D0. XMMatrixLookToLH: the axes are the normalized direction, up across it, and the two crossed.
Matrix44 Common_util_821DF0D0(const Vec4& eye, const Vec4& direction, const Vec4& up)
{
    const Vec4 axisZ = Vec3_Normalize(direction);
    const Vec4 axisX = Vec3_Normalize(Cross3(up, axisZ));
    const Vec4 axisY = Cross3(axisZ, axisX);
    const Vec4 back{-eye.x, -eye.y, -eye.z, -eye.w};
    return Matrix44{{{axisX.x, axisY.x, axisZ.x, 0.0f},
                     {axisX.y, axisY.y, axisZ.y, 0.0f},
                     {axisX.z, axisY.z, axisZ.z, 0.0f},
                     {Dot3(axisX, back), Dot3(axisY, back), Dot3(axisZ, back), 1.0f}}};
}

namespace
{
// The Taylor coefficients 0x82001030, 0x82000F20 and 0x820010A0 (cos), 0x82000F50, 0x820010B0 and 0x82000F70 (sin).
constexpr uint32_t kCosTerms[12] = {0x3F800000u, 0xBF000000u, 0x3D2AAAABu, 0xBAB60B61u, 0x37D00D01u, 0xB493F27Eu,
                                    0x310F76C8u, 0xAD49CBA5u, 0x29573F9Fu, 0xA53413C3u, 0x20F2A15Du, 0x9C8671CBu};
constexpr uint32_t kSinTerms[12] = {0x3F800000u, 0xBE2AAAABu, 0x3C088889u, 0xB9500D01u, 0x3638EF1Du, 0xB2D7322Bu,
                                    0x2F309231u, 0xAB573F9Fu, 0x274A963Cu, 0xA317A4DAu, 0x1EB8DC78u, 0x9A3B0DA1u};

float Dot4(const float* powers, const uint32_t* terms)
{
    return powers[0] * std::bit_cast<float>(terms[0]) + powers[1] * std::bit_cast<float>(terms[1]) +
           powers[2] * std::bit_cast<float>(terms[2]) + powers[3] * std::bit_cast<float>(terms[3]);
}
} // namespace

// The series Common_util_82209700 and the inlined XMVectorSinCos sum, up to the 23rd power.
void Math_SeriesSinCos(float y, float* sinOut, float* cosOut)
{
    const float y2 = y * y;
    const float y3 = y2 * y;

    const float even0[4] = {1.0f, y * y, y2 * y2, y3 * y3};
    const float y8 = even0[3] * y2;
    const float odd0[4] = {even0[0] * y, even0[1] * y, even0[2] * y, even0[3] * y};
    const float even1[4] = {even0[0] * y8, even0[1] * y8, even0[2] * y8, even0[3] * y8};
    const float odd1[4] = {odd0[0] * y8, odd0[1] * y8, odd0[2] * y8, odd0[3] * y8};
    const float even2[4] = {even1[0] * y8, even1[1] * y8, even1[2] * y8, even1[3] * y8};
    const float odd2[4] = {odd1[0] * y8, odd1[1] * y8, odd1[2] * y8, odd1[3] * y8};

    *cosOut = Dot4(even1, kCosTerms + 4) + Dot4(even2, kCosTerms + 8) + Dot4(even0, kCosTerms);
    *sinOut = Dot4(odd2, kSinTerms + 8) + Dot4(odd1, kSinTerms + 4) + Dot4(odd0, kSinTerms);
}

// 0x82209700. Wraps the angle into [-pi, pi], then sums the series.
void Common_util_82209700(float* sinOut, float* cosOut, float angle)
{
    constexpr float kPi = 3.14159274f;
    constexpr float kTwoPi = 6.28318548f;           // flt_8210987C
    constexpr float kInverseTwoPi = 0.159154937f;   // flt_82109928
    const float turns = std::trunc((angle + std::copysign(kPi, angle)) * kInverseTwoPi);
    Math_SeriesSinCos(std::fmaf(-turns, kTwoPi, angle), sinOut, cosOut);
}

// 0x823682E0, XMMatrixRotationX
Matrix44* Matrix_Rotation(Matrix44* out, float angle)
{
    float s;
    float c;
    Common_util_82209700(&s, &c, angle);
    *out = Matrix44{{{1.0f, 0.0f, 0.0f, 0.0f}, {0.0f, c, s, 0.0f}, {0.0f, -s, c, 0.0f}, {0.0f, 0.0f, 0.0f, 1.0f}}};
    return out;
}

// 0x82368280
void Matrix_Rotation_wrapper(Matrix44* out, float angle)
{
    Matrix44 m;
    *out = *Matrix_Rotation(&m, angle);
}

// 0x8225D5F0, XMMatrixRotationY
Matrix44* Matrix_util(Matrix44* out, float angle)
{
    float s;
    float c;
    Common_util_82209700(&s, &c, angle);
    *out = Matrix44{{{c, 0.0f, -s, 0.0f}, {0.0f, 1.0f, 0.0f, 0.0f}, {s, 0.0f, c, 0.0f}, {0.0f, 0.0f, 0.0f, 1.0f}}};
    return out;
}

// 0x8225FD18
void WarpPadEffect_util(Matrix44* out, float angle)
{
    Matrix44 m;
    *out = *Matrix_util(&m, angle);
}

// 0x821D1618. XMMatrixMultiply on matrices that may not be 16-byte aligned.
void Matrix4_MultiplyUnaligned(float* out, const float* a, const float* b)
{
    Matrix44 left;
    Matrix44 right;
    std::memcpy(&left, a, sizeof(left));
    std::memcpy(&right, b, sizeof(right));
    const Matrix44 product = Matrix44_Multiply(left, right);
    std::memcpy(out, &product, sizeof(product));
}

// 0x82270BF8. XMMatrixTranspose on matrices that may not be 16-byte aligned.
void Matrix4_Transpose(float* out, const float* m)
{
    Matrix44 in;
    std::memcpy(&in, m, sizeof(in));
    const Matrix44 transposed = Matrix44_Transpose(in);
    std::memcpy(out, &transposed, sizeof(transposed));
}

// 0x822095A8, XMMatrixRotationAxis
Matrix44* FallingSquaresEffect_util(Matrix44* out, const Vec4& axis, float angle)
{
    float s;
    float c;
    Common_util_82209700(&s, &c, angle);
    *out = Matrix44_RotationNormal(Vec3_Normalize(axis), s, c);
    return out;
}

// 0x82209868, XMMatrixRotationZ
Matrix44* Common_util_82209868(Matrix44* out, float angle)
{
    float s;
    float c;
    Common_util_82209700(&s, &c, angle);
    *out = Matrix44{{{c, s, 0.0f, 0.0f}, {-s, c, 0.0f, 0.0f}, {0.0f, 0.0f, 1.0f, 0.0f}, {0.0f, 0.0f, 0.0f, 1.0f}}};
    return out;
}

namespace
{
float AtanSeries(float x, float s)
{
    constexpr float kTerms[7] = {std::bit_cast<float>(0x3BDA2DC8u), std::bit_cast<float>(0x3D07995Fu),
                                 std::bit_cast<float>(0x3DA1CAAAu), std::bit_cast<float>(0x3E072044u),
                                 std::bit_cast<float>(0x3E4AB85Du), std::bit_cast<float>(0x3EAA93F3u),
                                 std::bit_cast<float>(0x3F7FFFB7u)};
    float sum = std::fmaf(s, kTerms[0], -kTerms[1]);
    sum = std::fmaf(sum, s, kTerms[2]);
    sum = std::fmaf(sum, s, -kTerms[3]);
    sum = std::fmaf(sum, s, kTerms[4]);
    sum = std::fmaf(sum, s, -kTerms[5]);
    return std::fmaf(sum, s, kTerms[6]) * x;
}
} // namespace

// 0x821E4478. A polynomial atan; past 1 it works on the reciprocal.
float Math_AtanFast(float x)
{
    if (x * x <= 1.0f)
        return AtanSeries(x, x * x);
    constexpr float kHalfPi = 1.57079637f; // flt_82000BD4
    const float reciprocal = 1.0f / x;
    const float series = AtanSeries(1.0f, reciprocal * reciprocal);
    if (x > 1.0f)
        return -std::fmaf(series, reciprocal, -kHalfPi);
    return -std::fmaf(series, reciprocal, kHalfPi);
}
