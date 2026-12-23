#include <bit>
#include <cmath>
#include <cstdint>

#include "core/math.h"
#include "game/klungos_dlc_game.h"

namespace
{
constexpr uint32_t kMaxOrder = 6; // the most D3DX has coefficients for

// The Xbox's halves have no infinity: exponent 31 is one more power of two, and what is past it stays at the largest.
uint16_t FloatToHalf(float value)
{
    constexpr uint32_t kLargest = 0x47FFEFFF;        // rounds to 0x7FFF
    constexpr uint32_t kSmallestNormal = 0x38800000; // 2^-14
    constexpr uint32_t kRebias = 112u << 23;
    constexpr uint32_t kSmallestShift = 24; // from here on nothing is left of the mantissa
    const uint32_t bits = std::bit_cast<uint32_t>(value);
    const uint32_t sign = (bits >> 16) & 0x8000;
    uint32_t magnitude = bits & 0x7FFFFFFF;
    if (magnitude > kLargest)
        return static_cast<uint16_t>(sign | 0x7FFF);
    if (magnitude < kSmallestNormal)
    {
        const uint32_t shift = 113 - (magnitude >> 23);
        magnitude = shift > kSmallestShift ? 0 : (0x800000 | (magnitude & 0x7FFFFF)) >> shift;
    }
    else
    {
        magnitude -= kRebias;
    }
    // To the nearest, and to the even one of two as near.
    const uint32_t rounded = (magnitude + 0xFFF + ((magnitude >> 13) & 1)) >> 13;
    return static_cast<uint16_t>(sign | (rounded & 0x7FFF));
}

// 0x827019C0, D3DX: D3DXSHEvalDirection. Always the first two bands, then those the order asks for.
void EvalDirection(float (&out)[kMaxOrder * kMaxOrder], uint32_t order, const Vec4& direction)
{
    const float x = direction.x;
    const float y = direction.y;
    const float z = direction.z;
    const float xx = x * x;
    const float yy = y * y;
    const float zz = z * z;
    const float n = 1.0f / std::sqrt(3.14159274f);
    const float n3 = std::sqrt(3.0f) * n;
    out[0] = n * 0.5f;
    out[1] = n3 * y * -0.5f;
    out[2] = n3 * z * 0.5f;
    out[3] = n3 * x * -0.5f;
    if (order <= 2)
        return;

    const float root5 = std::sqrt(5.0f);
    const float root15 = std::sqrt(15.0f);
    const float zz3 = zz * 3.0f - 1.0f;
    out[4] = y * x * (root15 * n) * 0.5f;
    out[5] = root15 * n * z * y * -0.5f;
    out[6] = zz3 * root5 * n * 0.25f;
    out[7] = z * x * (root15 * n) * -0.5f;
    out[8] = (xx - yy) * root15 * n * 0.25f;
    if (order <= 3)
        return;

    const float root2 = std::sqrt(2.0f);
    const float root35 = std::sqrt(35.0f);
    const float root105 = std::sqrt(105.0f);
    const float root42 = std::sqrt(21.0f) * root2;
    const float root70 = root35 * root2;
    const float zz5 = zz * 5.0f - 1.0f;
    const float xxx = xx * 3.0f - yy;
    const float yyy = -(yy * 3.0f - xx);
    out[9] = xxx * root70 * n * y * -0.125f;
    out[10] = root105 * (y * x) * n * z * 0.5f;
    out[11] = zz5 * root42 * n * y * -0.125f;
    out[12] = std::sqrt(7.0f) * (zz * 5.0f - 3.0f) * n * z * 0.25f;
    out[13] = n * x * zz5 * root42 * -0.125f;
    out[14] = n * z * root105 * (xx - yy) * 0.25f;
    out[15] = yyy * root70 * n * x * -0.125f;
    if (order <= 4)
        return;

    const float root10 = root2 * root5;
    const float zz7 = zz * 7.0f - 1.0f;
    const float zz73 = zz * 7.0f - 3.0f;
    const float fourfold = yy * yy - (yy * xx * 6.0f - xx * xx);
    out[16] = root35 * (xx - yy) * n * y * x * 0.75f;
    out[17] = xxx * n * root70 * z * y * -0.375f;
    out[18] = zz7 * (n * x) * root5 * y * 0.75f;
    out[19] = zz73 * root10 * (n * z) * y * -0.375f;
    out[20] = (zz * zz * 35.0f - zz * 30.0f + 3.0f) * n * 0.1875f;
    out[21] = zz73 * root10 * (z * x) * n * -0.375f;
    out[22] = zz7 * (xx - yy) * root5 * n * 0.375f;
    out[23] = yyy * n * root70 * z * x * -0.375f;
    out[24] = fourfold * root35 * n * 0.1875f;
    if (order <= 5)
        return;

    const float root385 = std::sqrt(385.0f);
    const float root770 = root385 * root2;
    const float root1155 = std::sqrt(1155.0f);
    const float root154 = std::sqrt(77.0f) * root2;
    const float root165 = std::sqrt(165.0f);
    const float zz9 = zz * 9.0f - 1.0f;
    const float zz21 = zz * zz * 21.0f - zz * 14.0f + 1.0f;
    out[25] = (xx * xx * 5.0f - yy * xx * 10.0f + yy * yy) * root154 * n * y * -0.09375f;
    out[26] = root385 * (xx - yy) * n * z * y * x * 0.75f;
    out[27] = zz9 * root770 * (xxx * n) * y * -0.03125f;
    out[28] = root1155 * (z * x) * zz3 * n * y * 0.25f;
    out[29] = zz21 * (root165 * n) * y * -0.0625f;
    out[30] = std::sqrt(11.0f) * (zz * zz * 63.0f - zz * 70.0f + 15.0f) * n * z * 0.0625f;
    out[31] = zz21 * (root165 * n) * x * -0.0625f;
    out[32] = root1155 * (n * z) * (xx - yy) * zz3 * 0.125f;
    out[33] = zz9 * root770 * (yyy * n) * x * -0.03125f;
    out[34] = root385 * fourfold * (n * z) * 0.1875f;
    out[35] = (yy * yy * 5.0f + (xx * xx - yy * xx * 10.0f)) * root154 * n * x * -0.09375f;
}

void Scale(float* out, const float* coefficients, uint32_t count, float scale)
{
    for (uint32_t i = 0; i < count; ++i)
        out[i] = coefficients[i] * scale;
}

// One channel of the hemisphere light: its mean in the first band, the way to the top in the second, then zeros.
void HemisphereChannel(float* out, uint32_t order, const Vec4& direction, float top, float bottom)
{
    constexpr float kNormal = 1.5f;
    const float rootPi = std::sqrt(3.14159274f);
    const float rootPiThird = std::sqrt(1.04719758f);
    const float mean = (bottom + top) * 0.5f;
    const float constant = rootPi * mean * 2.0f * kNormal;
    const float linear = (top - mean) * rootPiThird * 2.0f * kNormal;
    out[0] = constant;
    out[1] = -direction.y * linear;
    out[2] = direction.z * linear;
    out[3] = -direction.x * linear;
    for (uint32_t i = 4; i < order * order; ++i)
        out[i] = 0.0f;
}
} // namespace

// 0x826FE018, D3DX: D3DXMatrixScaling
Matrix44* Common_util_826FE018(Matrix44* out, float x, float y, float z)
{
    *out = Matrix44_Scaling(x, y, z);
    return out;
}

// 0x826FE130, D3DX: D3DXMatrixTranslation
Matrix44* Class82121B88_util_826FE130(Matrix44* out, float x, float y, float z)
{
    *out = Matrix44{{{1.0f, 0.0f, 0.0f, 0.0f}, {0.0f, 1.0f, 0.0f, 0.0f}, {0.0f, 0.0f, 1.0f, 0.0f}, {x, y, z, 1.0f}}};
    return out;
}

// 0x826FE200, D3DX: D3DXMatrixRotationZ. The same series as Common_util_82209868, inlined on the Xbox.
Matrix44* Class82121B88_util_826FE200(Matrix44* out, float angle)
{
    return Common_util_82209868(out, angle);
}

// 0x826FDF70, D3DX: D3DXVec2TransformCoord
D3DXVector2* Class82121B88_util_826FDF70(D3DXVector2* out, const D3DXVector2* v, const Matrix44* m)
{
    const float x = std::fma(v->x, m->r[0].x, std::fma(v->y, m->r[1].x, m->r[3].x));
    const float y = std::fma(v->x, m->r[0].y, std::fma(v->y, m->r[1].y, m->r[3].y));
    const float w = std::fma(v->x, m->r[0].w, std::fma(v->y, m->r[1].w, m->r[3].w));
    const float inverse = 1.0f / w;
    out->x = x * inverse;
    out->y = y * inverse;
    return out;
}

// 0x826FDEC0, D3DX: D3DXFloat32To16Array
uint16_t* Common_util_826FDEC0(uint16_t* out, const float* in, uint32_t count)
{
    for (uint32_t i = 0; i < count; ++i)
        out[i] = FloatToHalf(in[i]);
    return out;
}

// 0x8226ABE0, D3DX: D3DXSHEvalHemisphereLight. The direction isn't normalized, and red can't be null.
int32_t WorldEnvironment_util(uint32_t order, const Vec4* direction, Vec4 top, Vec4 bottom, float* red, float* green,
                              float* blue)
{
    HemisphereChannel(red, order, *direction, top.x, bottom.x);
    if (green)
        HemisphereChannel(green, order, *direction, top.y, bottom.y);
    if (blue)
        HemisphereChannel(blue, order, *direction, top.z, bottom.z);
    return 0;
}

// 0x82701F28, D3DX: D3DXSHEvalDirectionalLight. The Xbox returns 0; red can't be null.
void Vehicle_util_helper_82701F28(uint32_t order, const Vec4* direction, float red, float green, float blue,
                                  float* redOut, float* greenOut, float* blueOut)
{
    const float pi = std::bit_cast<float>(0x40490FDCu); // flt_82007D04, a step above the nearest
    float coefficients[kMaxOrder * kMaxOrder];
    EvalDirection(coefficients, order, *direction);
    float weight = order > 2 ? 1.0625f : 0.75f;
    if (order > 4)
        weight -= 0.09375f;
    const float scale = pi / weight;
    const uint32_t count = order * order;
    Scale(redOut, coefficients, count, scale * red);
    if (greenOut)
        Scale(greenOut, coefficients, count, scale * green);
    if (blueOut)
        Scale(blueOut, coefficients, count, scale * blue);
}
