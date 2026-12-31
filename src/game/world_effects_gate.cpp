#include "game/world_effects_gate.h"

#include <algorithm>
#include <bit>
#include <cmath>
#include <iterator>

#include "core/io/file_requests.h"
#include "game/asset_handlers.h"
#include "game/draw_context.h"
#include "game/engine.h"
#include "game/entity.h"
#include "game/entity_math.h"
#include "game/global_shaders.h"
#include "game/level_shapes.h"
#include "libraries/d3d.h"

namespace
{
constexpr int32_t kSquaresBucket = 5;
constexpr int32_t kGateBucket = 22;
constexpr float kTwoPi = 6.2831855f; // flt_8210987C

constexpr uint32_t kTriangleFan = 5;
constexpr uint32_t kTriangleStrip = 6;
constexpr uint32_t kQuadList = 13;
constexpr uint64_t kVertexConstants4To7 = 1ull << 62;
constexpr uint64_t kPixelConstants0To3 = 1ull << 63;
constexpr uint64_t kColourWriteDirty = 1ull << 37;

// A vertex of the 0x82D9BAB4 declaration.
struct LitVertex
{
    float x, y, z;
    float nx, ny, nz;
};

// A vertex of the 0x82D9BA8C declaration.
struct TrailVertex
{
    float x, y, z;
    float u0, v0;
    float u1, v1;
    uint32_t colour;
};

// A vertex of the 0x82D9BA7C declaration.
struct MiddleVertex
{
    float x, y, z;
    float u, v;
    uint32_t colour;
};

// The next random value from 0 up to 1.
float RandomUnit()
{
    g_randomSeed = g_randomSeed * 1664525u + 1013904223u;
    return std::bit_cast<float>((g_randomSeed & 0x7FFFFFu) | 0x3F800000u) - 1.0f;
}

Vec4 Add(const Vec4& a, const Vec4& b)
{
    return Vec4{a.x + b.x, a.y + b.y, a.z + b.z, a.w + b.w};
}

Vec4 Sub(const Vec4& a, const Vec4& b)
{
    return Vec4{a.x - b.x, a.y - b.y, a.z - b.z, a.w - b.w};
}

Vec4 Scale(const Vec4& v, float s)
{
    return Vec4{v.x * s, v.y * s, v.z * s, v.w * s};
}

float Length3(const Vec4& v)
{
    return std::sqrt(v.x * v.x + v.y * v.y + v.z * v.z);
}

Vec4 TransformPoint(const Matrix44& m, const Vec4& p)
{
    return Add(Vec3_TransformNormal(p, m), m.r[3]);
}

Vec4 UnpackColour(uint32_t rgba)
{
    constexpr float kByteScale = 1.0f / 255.0f;
    return Vec4{static_cast<float>(rgba >> 24) * kByteScale, static_cast<float>((rgba >> 16) & 0xFF) * kByteScale,
                static_cast<float>((rgba >> 8) & 0xFF) * kByteScale, static_cast<float>(rgba & 0xFF) * kByteScale};
}

void PutConstant(float* out, const Vec4& value)
{
    out[0] = value.x;
    out[1] = value.y;
    out[2] = value.z;
    out[3] = value.w;
}

void SetDeclaration(D3DDevice* device, D3DVertexDeclaration* declaration)
{
    device->vertexDeclaration = declaration;
    device->dirtyStates |= 0x80000;
}

void SetCullBits(D3DDevice* device, uint32_t value)
{
    device->rasterMode = (device->rasterMode & ~7u) | value;
    device->dirtyStates |= 0x40;
}

// Depth tested, without alphaTest's bit 3; depthWrite goes to depthStencil's bit 2.
void SetDepthState(D3DDevice* device, bool depthWrite)
{
    device->alphaTest &= ~8u;
    device->dirtyStates |= 0x40200;
    device->depthEnabled = 1;
    device->depthStencil = (device->depthStencil & ~2u) | (device->depthStencilSurface ? 2u : 0u);
    device->dirtyStates |= 0x20800;
    device->depthStencil = (device->depthStencil & ~4u) | (depthWrite ? 4u : 0u);
    device->dirtyStates |= 0x800;
}

// colourWriteMasks's low four bits follow colourWriteMask while renderTarget is set.
void SetColourWrite(D3DDevice* device, uint32_t value)
{
    device->colourWriteMask = value;
    device->colourWriteMasks = (device->colourWriteMasks & ~0xFu) | (device->renderTarget ? value : 0u);
    device->dirtyStates |= kColourWriteDirty;
}

// The sampler's u and v clamps, bits 10 and 13 of its fetch word 0.
void SetClamp(D3DDevice* device, uint32_t sampler, uint32_t value)
{
    uint32_t& fetch = device->fetchConstants[sampler][0];
    fetch = (fetch & ~0xFC00u) | (value << 10) | (value << 13);
    device->dirtyFetchConstants |= (1ull << 31) >> sampler;
}

void PutLitVertex(LitVertex* vertex, const Vec4& position, const Vec4& normal)
{
    *vertex = {position.x, position.y, position.z, normal.x, normal.y, normal.z};
}
} // namespace

// 0x8230F020
FallingSquaresEffect::FallingSquaresEffect(GameWorld* world, const Vec4& position, uint32_t colour)
    : LinkedWorldObject(world, kSquaresBucket), basePosition(position), bottomRadius(0.3f), startHeight(3.0f), topRadius(1.4f), maxHalfWidth(0.03f),
      fallTime(1.3f), emissionTimeLeft(2.0f), turnSpeed(6.0f), squareColour(colour), squaresPerSecond(196.92308f), owedSquares(0.0f), isStopped(0), oldestSquare(0),
      nextSquare(0), squares{}
{
    constexpr float kReachSquared = 4.21f; // flt_8210A1A0
    center = position;
    center.y += 1.5f;
    flags |= 2;
    radius = std::sqrt(kReachSquared) + maxHalfWidth;
}

// 0x8230F138 is the deleting form of the base's destructor.
// 0x8230F190. Makes squares while emissionTimeLeft lasts, dropping the oldest once the ring is full, then only drops.
int32_t FallingSquaresEffect::Update(float frameTime, int32_t index)
{
    constexpr float kOrbitSpeed = 4.0f; // flt_821089D8
    constexpr float kShare = 0.7f;      // flt_8210050C
    owedSquares = squaresPerSecond * frameTime + owedSquares;
    if (emissionTimeLeft <= 0.0f)
    {
        while (owedSquares > 1.0f)
        {
            owedSquares -= 1.0f;
            if (++oldestSquare == kSquares)
                oldestSquare = 0;
        }
    }
    else
    {
        while (owedSquares > 1.0f)
        {
            Square& square = squares[nextSquare];
            square.height = startHeight;
            square.orbitAngle = RandomUnit() * kTwoPi;
            square.radiusShare = RandomUnit() * kShare + 0.3f;
            square.halfWidth = (RandomUnit() * kShare + kShare) * maxHalfWidth;
            square.turnAngle = RandomUnit() * kTwoPi;
            const float z = RandomUnit() * 2.0f - 1.0f;
            const float y = RandomUnit() * 2.0f - 1.0f;
            const float x = RandomUnit() * 2.0f - 1.0f;
            square.turnAxis = Vec3_Normalize(Vec4{x, y, z, 0.0f});
            owedSquares -= 1.0f;
            if (++nextSquare == kSquares)
                nextSquare = 0;
            if (nextSquare == oldestSquare && ++oldestSquare == kSquares)
                oldestSquare = 0;
        }
        emissionTimeLeft -= frameTime;
    }

    const float turn = turnSpeed * frameTime;
    const float fall = startHeight / fallTime * frameTime;
    for (Square& square : squares)
    {
        square.height -= fall;
        square.orbitAngle += frameTime * kOrbitSpeed;
        square.turnAngle += turn;
    }

    Values& values = slotValues[index];
    std::copy(std::begin(squares), std::end(squares), values.squares);
    values.oldestSquare = oldestSquare;
    values.nextSquare = nextSquare;
    return isStopped;
}

// 0x8230F548. "diffuse" and "positionlit", unblended, writing depth.
void FallingSquaresEffect::BeginDraw(const RenderFrameMessage* message)
{
    DrawContext* const context = message->drawContext;
    D3DDevice* const device = context->device;
    D3DDevice_SetPixelShader(device, g_pixelShaders[0]);
    D3DDevice_SetVertexShader(device, g_positionLitVertexShader);
    SetDeclaration(device, g_positionNormalDecl);
    D3DDevice_SetAlphaBlendEnable(device, 0);
    SetDepthState(device, true);
    DrawContext_SetWorldViewProjection(context, nullptr);
}

// 0x8230F620. The squares as quads, lit from both sides with the context's light and ambient times the colour.
void FallingSquaresEffect::Draw(const RenderFrameMessage* message, int32_t slot)
{
    const Values& values = slotValues[slot];
    int32_t count = values.nextSquare - values.oldestSquare;
    if (count < 0)
        count += kSquares;
    if (count <= 0)
        return;

    const DrawContext* const context = message->drawContext;
    D3DDevice* const device = context->device;
    SetCullBits(device, 0);
    const Vec4 colour = UnpackColour(squareColour);
    const Vec4& light = context->lightColour;
    const Vec4& ambient = context->ambientColour;
    PutConstant(device->vertexConstant4, context->lightDirection);
    PutConstant(device->vertexConstant5, Vec4{colour.x * light.x, colour.y * light.y, colour.z * light.z, colour.w});
    PutConstant(device->vertexConstant6, Vec4{colour.x * ambient.x, colour.y * ambient.y, colour.z * ambient.z,
                                     colour.w * ambient.w});
    device->dirtyVertexConstants |= kVertexConstants4To7;

    auto* vertex = static_cast<LitVertex*>(
        D3DDevice_BeginVertices(device, kQuadList, static_cast<uint32_t>(count) * 4, sizeof(LitVertex)));
    if (vertex)
    {
        int32_t next = values.oldestSquare;
        for (; count != 0; --count)
        {
            const Square& square = values.squares[next];
            float s = 0.0f;
            float c = 0.0f;
            Math_SinCos(square.orbitAngle, &s, &c);
            const float height = std::max(square.height, 0.0f) / startHeight;
            const float radius = square.radiusShare * Math_Remap(height * height, 0.0f, 1.0f, bottomRadius, topRadius);
            Matrix44 turn;
            Matrix44_RotationAxis(&turn, square.turnAxis, square.turnAngle);
            const Vec4 across = Scale(turn.r[0], square.halfWidth);
            const Vec4 up = Scale(turn.r[1], square.halfWidth);
            const Vec4& normal = turn.r[2];
            const Vec4 middle{radius * s + basePosition.x, square.height + basePosition.y, radius * c + basePosition.z, basePosition.w};
            const Vec4 left = Sub(middle, across);
            const Vec4 right = Add(middle, across);
            PutLitVertex(vertex++, Sub(left, up), normal);
            PutLitVertex(vertex++, Add(left, up), normal);
            PutLitVertex(vertex++, Add(right, up), normal);
            PutLitVertex(vertex++, Sub(right, up), normal);
            if (++next >= kSquares)
                next = 0;
        }
        device->commandPosition = device->verticesEnd;
    }
    SetCullBits(device, 2);
}

// 0x8230FA90
AirGateEffect::AirGateEffect(GameWorld* world, int32_t trails, float radius, float halfWidth, Entity* entity,
                             const AssetId* picture, const AssetId* middle, const AssetId* trail0,
                             const AssetId* trail1, int32_t rectangle, const Vec4& position, const Vec4& axis)
    : LinkedWorldObject(world, kGateBucket), trailHeads{}, gateEntity(entity), trailCount(trails), drawsInSlot{}, slotColours{}, showsPicture{},
      drawsMiddle{}, drawsTrails{}, isRectangle(rectangle), trailHalfWidth(halfWidth), gateHalfWidth(0.0f), gateHalfHeight(0.0f), gateAngles{}, isStopped(0),
      middleScrolls{}, trailScrollU(0.0f), trailScrollV(0.0f)
{
    center = position;
    Matrix44 turn;
    Matrix44_RotationAxis(&turn, axis, kTwoPi / static_cast<float>(trails * 4));
    Matrix44 toOrigin = *Matrix4_GetIdentity();
    toOrigin.r[3] = Vec4{-position.x, -position.y, -position.z, 1.0f};
    Matrix44 back = *Matrix4_GetIdentity();
    back.r[3] = Vec4{position.x, position.y, position.z, 1.0f};
    stepBackTransform = Matrix44_Multiply(Matrix44_Multiply(toOrigin, turn), back);
    pictureTexture = static_cast<TextureAsset*>(Asset_Get(picture, 0));
    middleTexture = static_cast<TextureAsset*>(Asset_Get(middle, 0));
    trailTexture = static_cast<TextureAsset*>(Asset_Get(trail0, 0));
    secondTrailTexture = static_cast<TextureAsset*>(Asset_Get(trail1, 0));
    flags |= 2;
    this->radius = radius + 1.0f;
}

// 0x8230FDC0 is the deleting form: the destructor and Mem_Free.
// 0x8230FE18
AirGateEffect::~AirGateEffect()
{
    if (pictureTexture)
        WorldObjectHolder_HoldAsset(world->objectHolder, pictureTexture);
    if (middleTexture)
        WorldObjectHolder_HoldAsset(world->objectHolder, middleTexture);
    if (trailTexture)
        WorldObjectHolder_HoldAsset(world->objectHolder, trailTexture);
    if (secondTrailTexture)
        WorldObjectHolder_HoldAsset(world->objectHolder, secondTrailTexture);
}

// 0x8230FEB8. Steps the scrolls, each kept from 0 to 1.
int32_t AirGateEffect::Update(float frameTime, int32_t index)
{
    constexpr float kMiddleSpeed = 1.5f; // flt_821080B4
    constexpr float kTrailSpeedU = 0.5f; // flt_82000B88
    constexpr float kTrailSpeedV = 1.073f; // flt_82109958
    for (int i = 0; i < 2; ++i)
    {
        if (drawsTrails[i] == 0)
            continue;
        middleScrolls[i] -= frameTime * kMiddleSpeed;
        if (middleScrolls[i] < 0.0f)
            middleScrolls[i] += 1.0f;
    }
    trailScrollU += frameTime * kTrailSpeedU;
    trailScrollV -= frameTime * kTrailSpeedV;
    if (trailScrollU > 1.0f)
        trailScrollU -= 1.0f;
    if (trailScrollV < 0.0f)
        trailScrollV += 1.0f;

    Values& values = slotValues[index];
    std::copy(&trailHeads[0][0], &trailHeads[0][0] + kMaxTrails * 2, &values.trailHeads[0][0]);
    values.position = center;
    std::copy(std::begin(gateAngles), std::end(gateAngles), values.gateAngles);
    values.trailScrollU = trailScrollU;
    values.trailScrollV = trailScrollV;
    for (int i = 0; i < 2; ++i)
    {
        values.slotColours[i] = slotColours[i];
        values.drawsInSlot[i] = drawsInSlot[i];
        values.showsPicture[i] = showsPicture[i];
        values.drawsMiddle[i] = drawsMiddle[i];
        values.drawsTrails[i] = drawsTrails[i];
        values.middleScrolls[i] = middleScrolls[i];
    }
    return isStopped;
}

// 0x82310030. Blended, without writing depth.
void AirGateEffect::BeginDraw(const RenderFrameMessage* message)
{
    D3DDevice* const device = message->drawContext->device;
    D3DDevice_SetAlphaBlendEnable(device, 1);
    SetDepthState(device, false);
    D3DDevice_SetSeparateAlphaBlendEnable(device, 1);
    D3DDevice_SetBlendOp(device, 0);
    D3DDevice_SetSrcBlend(device, 6);
    D3DDevice_SetDestBlend(device, 7);
    D3DDevice_SetBlendOpAlpha(device, 0);
    D3DDevice_SetSrcBlendAlpha(device, 1);
    D3DDevice_SetDestBlendAlpha(device, 1);
}

namespace
{
constexpr int kTrailPoints = 5;       // along a trail round a circle
constexpr int kCircleCorners = 65;    // round the middle; the last is the first again
constexpr float kMiddleEdge = 0.93f;  // flt_820FF3A4, how far out of the gate's edge the middle reaches

// One of a trail's two edges: the odd trails run the first texture the other way across.
void PutTrailVertex(TrailVertex* vertex, const Vec4& position, int32_t trail, bool second, float firstV,
                    const AirGateEffect::Values& values, float secondV, uint32_t colour)
{
    const float u0 = ((trail & 1) != 0) != second ? 1.0f : 0.0f;
    const float u1 = ((trail & 2) != 0) != second ? 1.0f : 0.0f;
    *vertex = {position.x, position.y, position.z, u0, firstV, values.trailScrollU + u1, secondV + values.trailScrollV, colour};
}

// Round a circle, a trail follows the circle back a quarter of the way at a time, fading out.
TrailVertex* PutCircleTrail(TrailVertex* vertex, const AirGateEffect* gate, const AirGateEffect::Values& values,
                            int32_t trail, uint32_t viewport, const Vec4& view)
{
    constexpr float kStepV0 = 0.25f; // flt_82108AAC
    constexpr float kStepV1 = 0.5f;  // flt_82000B88
    constexpr uint32_t kStepAlpha = 51;
    Vec4 point = values.trailHeads[trail][viewport].position;
    for (int i = 0; i < kTrailPoints; ++i)
    {
        const Vec4 next = TransformPoint(gate->stepBackTransform, point);
        const Vec4 side = Scale(Vec3_Normalize(Vec3_Cross(view, Sub(point, next))), gate->trailHalfWidth * 2.0f);
        const uint32_t colour =
            (static_cast<uint32_t>(kTrailPoints - 1 - i) * kStepAlpha << 24) | values.slotColours[viewport];
        const float firstV = static_cast<float>(i) * kStepV0;
        const float secondV = static_cast<float>(i) * kStepV1;
        // The ends are doubled to join the strips.
        for (int k = i == 0 ? 2 : 1; k > 0; --k)
            PutTrailVertex(vertex++, Add(point, side), trail, false, firstV, values, secondV, colour);
        for (int k = i == kTrailPoints - 1 ? 2 : 1; k > 0; --k)
            PutTrailVertex(vertex++, Sub(point, side), trail, true, firstV, values, secondV, colour);
        point = next;
    }
    return vertex;
}

// Round a rectangle, a trail runs straight back along its edge and shrinks as it comes to a corner.
TrailVertex* PutRectangleTrail(TrailVertex* vertex, const AirGateEffect* gate, const AirGateEffect::Values& values,
                               int32_t trail, uint32_t viewport, const Vec4& view)
{
    constexpr uint32_t kHeadAlpha = 0xBE000000;
    constexpr float kTailV1 = 2.0f; // flt_820FF0B0
    const float spacing = (gate->gateHalfWidth + gate->gateHalfHeight) * 4.0f / static_cast<float>(gate->trailCount);
    const AirGateEffect::Trail& entry = values.trailHeads[trail][viewport];
    const Vec4 head = entry.position;
    const Vec4 out = Sub(head, values.position);
    const float outUp = std::fabs(head.y - values.position.y);
    const float outAcross = std::sqrt(out.x * out.x + out.z * out.z);
    Vec4 heading = Sub(head, entry.lastPosition);
    float length;
    if (outUp / gate->gateHalfHeight > outAcross / gate->gateHalfWidth)
    {
        heading.y = 0.0f;
        length = Math_Remap(outAcross, gate->gateHalfWidth - spacing, gate->gateHalfWidth, spacing, 0.0f);
    }
    else
    {
        heading.x = 0.0f;
        heading.z = 0.0f;
        length = Math_Remap(outUp, gate->gateHalfHeight - spacing, gate->gateHalfHeight, spacing, 0.0f);
    }
    const Vec4 along = Scale(Vec3_Normalize(heading), length);
    const Vec4 side = Scale(Vec3_Normalize(Vec3_Cross(view, along)), gate->trailHalfWidth * 2.0f);
    const Vec4 tail = Sub(head, along);
    const uint32_t colour = values.slotColours[viewport];
    for (int k = 0; k < 2; ++k)
        PutTrailVertex(vertex++, Add(head, side), trail, false, 0.0f, values, 0.0f, colour | kHeadAlpha);
    PutTrailVertex(vertex++, Sub(head, side), trail, true, 0.0f, values, 0.0f, colour | kHeadAlpha);
    PutTrailVertex(vertex++, Add(tail, side), trail, false, 1.0f, values, kTailV1, colour);
    for (int k = 0; k < 2; ++k)
        PutTrailVertex(vertex++, Sub(tail, side), trail, true, 1.0f, values, kTailV1, colour);
    return vertex;
}

void DrawTrails(const AirGateEffect* gate, const RenderFrameMessage* message, const AirGateEffect::Values& values)
{
    constexpr uint32_t kCircleVertices = 12;
    constexpr uint32_t kRectangleVertices = 6;
    const DrawContext* const context = message->drawContext;
    D3DDevice* const device = context->device;
    D3DDevice_SetPixelShader(device, g_checkpointTrailPixelShader);
    D3DDevice_SetVertexShader(device, g_textureX2ColourVertexShader);
    SetDeclaration(device, g_positionTextureX2ColourDecl);
    TextureResource_BindToSampler(gate->trailTexture, 0, device);
    TextureResource_BindToSampler(gate->secondTrailTexture, 1, device);
    SetClamp(device, 0, 2);
    SetClamp(device, 1, 0);
    SetColourWrite(device, 7);

    const uint32_t each = gate->isRectangle ? kRectangleVertices : kCircleVertices;
    auto* vertex = static_cast<TrailVertex*>(D3DDevice_BeginVertices(
        device, kTriangleStrip, static_cast<uint32_t>(gate->trailCount) * each, sizeof(TrailVertex)));
    if (!vertex)
        return;
    for (int32_t i = 0; i < gate->trailCount; ++i)
    {
        if (gate->isRectangle)
            vertex = PutRectangleTrail(vertex, gate, values, i, message->viewport, context->viewDirection);
        else
            vertex = PutCircleTrail(vertex, gate, values, i, message->viewport, context->viewDirection);
    }
    device->commandPosition = device->verticesEnd;
}

// The middle's shape in the gate's space, a strip or a fan of a rectangle or a circle one unit out.
// The picture repeats across it; the plain one fades from its middle, where v is 3, to its edge.
void PutMiddle(D3DDevice* device, bool rectangle, bool picture, float aspect, uint32_t colour)
{
    constexpr float kPictureRepeat = 5.0f;          // flt_82104B08, round a circle
    constexpr float kPictureRectangleRepeat = 4.0f; // flt_821089D8
    constexpr float kPlainMiddleV = 3.0f;           // flt_8210219C
    constexpr float kCornerTurn = 0.015625f;        // flt_82109D64
    static constexpr float kStrip[4][2] = {{-1.0f, -1.0f}, {-1.0f, 1.0f}, {1.0f, -1.0f}, {1.0f, 1.0f}};
    static constexpr float kFan[5][2] = {{-1.0f, -1.0f}, {-1.0f, 1.0f}, {1.0f, 1.0f}, {1.0f, -1.0f}, {-1.0f, -1.0f}};

    const bool strip = rectangle && picture;
    const uint32_t count = strip ? 4 : rectangle ? 6 : kCircleCorners + 1;
    auto* vertex = static_cast<MiddleVertex*>(
        D3DDevice_BeginVertices(device, strip ? kTriangleStrip : kTriangleFan, count, sizeof(MiddleVertex)));
    if (!vertex)
        return;
    if (strip)
    {
        for (const auto& corner : kStrip)
            *vertex++ = {corner[0] * kMiddleEdge, corner[1] * kMiddleEdge, 0.0f,
                         aspect * kPictureRectangleRepeat * corner[0], corner[1] * kPictureRectangleRepeat, colour};
    }
    else
    {
        *vertex++ = {0.0f, 0.0f, 0.0f, 0.0f, picture ? 0.0f : kPlainMiddleV, colour};
        if (rectangle)
        {
            for (const auto& corner : kFan)
                *vertex++ = {corner[0] * kMiddleEdge, corner[1] * kMiddleEdge, 0.0f, 0.0f, 0.0f, colour};
        }
        else
        {
            for (int i = 0; i < kCircleCorners; ++i)
            {
                float s = 0.0f;
                float c = 0.0f;
                Math_SinCos(static_cast<float>(i) * kTwoPi * kCornerTurn, &s, &c);
                const float x = s * kMiddleEdge;
                const float y = c * kMiddleEdge;
                *vertex++ = {x, y, 0.0f, picture ? x * kPictureRepeat : 0.0f, picture ? y * kPictureRepeat : 0.0f,
                             colour};
            }
        }
    }
    device->commandPosition = device->verticesEnd;
}

// The middle's alpha goes from 32 at the gate to 220 at 35 units off it.
void DrawMiddle(const AirGateEffect* gate, const RenderFrameMessage* message, const AirGateEffect::Values& values)
{
    constexpr float kFarDistance = 35.0f; // flt_82DA28A0
    constexpr float kNearAlpha = 32.0f;   // flt_821089B8
    constexpr float kFarAlpha = 220.0f;   // flt_8210A2C8
    DrawContext* const context = message->drawContext;
    D3DDevice* const device = context->device;
    const uint32_t viewport = message->viewport;
    SetColourWrite(device, 7);

    float reach;
    Matrix44 place;
    if (gate->isRectangle)
    {
        reach = std::max(gate->gateHalfWidth, gate->gateHalfHeight);
        place = Matrix44_Scaling(gate->gateHalfWidth, gate->gateHalfHeight, 1.0f);
    }
    else
    {
        reach = Length3(Sub(values.trailHeads[0][viewport].position, values.position));
        place = Matrix44_Scaling(reach, reach, reach);
    }
    place = Matrix44_Multiply(place, Matrix44_RotationQuaternion(Quat_FromEuler(values.gateAngles)));
    place.r[3] = Vec4{values.position.x, values.position.y, values.position.z, 1.0f};
    DrawContext_SetWorldViewProjection(context, &place);

    const float distance = Length3(Sub(context->eye, values.position)) - reach;
    const uint32_t alpha =
        static_cast<uint32_t>(Math_Remap(distance, 0.0f, kFarDistance, kNearAlpha, kFarAlpha)) << 24;
    D3DDevice_SetVertexShader(device, g_vertexShaders[0]);
    SetDeclaration(device, g_positionTextureColourDecl);
    SetClamp(device, 0, 0);
    if (values.showsPicture[viewport] && gate->pictureTexture)
    {
        D3DDevice_SetPixelShader(device, g_textureDiffusePixelShader);
        D3DDevice_SetSamplerMagFilter(device, 0, 0);
        D3DDevice_SetSamplerMinFilter(device, 0, 1);
        TextureResource_BindToSampler(gate->pictureTexture, 0, device);
        const float aspect = gate->isRectangle ? gate->gateHalfWidth / gate->gateHalfHeight : 1.0f;
        PutMiddle(device, gate->isRectangle != 0, true, aspect, alpha | 0xFFFFFF);
    }
    else
    {
        D3DDevice_SetPixelShader(device, g_checkpointCirclePixelShader);
        TextureResource_BindToSampler(gate->middleTexture, 0, device);
        PutConstant(device->pixelConstant0, Vec4{values.middleScrolls[viewport], 0.0f, 0.0f, 0.0f});
        device->dirtyPixelConstants |= kPixelConstants0To3;
        PutMiddle(device, gate->isRectangle != 0, false, 1.0f, values.slotColours[viewport] | alpha);
    }
}
} // namespace

// 0x823100F8
void AirGateEffect::Draw(const RenderFrameMessage* message, int32_t slot)
{
    const Values& values = slotValues[slot];
    const uint32_t viewport = message->viewport;
    if (!values.drawsInSlot[viewport])
        return;
    DrawContext* const context = message->drawContext;
    D3DDevice* const device = context->device;
    DrawContext_SetWorldViewProjection(context, nullptr);
    SetCullBits(device, 0);
    for (uint32_t sampler = 0; sampler < 2; ++sampler)
    {
        D3DDevice_SetSamplerMinFilter(device, sampler, 1);
        D3DDevice_SetSamplerMagFilter(device, sampler, 1);
    }
    if (values.drawsTrails[viewport])
        DrawTrails(this, message, values);
    if (values.drawsMiddle[viewport])
        DrawMiddle(this, message, values);
    SetColourWrite(device, 15);
    SetCullBits(device, 2);
}

// 0x823117F0
void AirGateEffect::HandleMessage(void* message)
{
    const auto* const base = static_cast<const WorldMessage*>(message);
    if (base->type != kObjMsgSceneAvatarRemoved || !gateEntity)
        return;
    if (static_cast<const WorldMessageObject*>(base)->object == gateEntity)
    {
        gateEntity = nullptr;
        isStopped = 1;
    }
}
