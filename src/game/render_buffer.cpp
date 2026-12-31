#include <algorithm>
#include <cfloat>
#include <cmath>
#include <cstring>

#include "core/math.h"
#include "core/memory.h"
#include "core/recursive_lock.h"
#include "game/camera.h"
#include "game/display.h"
#include "game/engine.h"
#include "game/entity.h"
#include "game/entity_math.h"
#include "game/level_script.h"
#include "game/level_shapes.h"
#include "game/model_instance.h"
#include "game/movie.h"
#include "game/multiplayer.h"
#include "game/profiles.h"
#include "game/render_frame.h"
#include "game/session.h"
#include "game/worlds.h"

namespace
{
constexpr int kViewportCount = 2;
constexpr int kCascadeCount = 3;
constexpr int kLightCount = 80;
constexpr float kShadowMapSize = 2048.0f;
constexpr float kShadowTileSize = 512.0f;
constexpr double kRoundBias = 0.4999999990; // dbl_82109918

// x·r0 + y·r1 + z·r2 + r3, as the vmaddfp chains do it.
Vec4 TransformPoint(const Vec4& p, const Matrix44& m)
{
    return Vec4{p.x * m.r[0].x + p.y * m.r[1].x + p.z * m.r[2].x + m.r[3].x,
                p.x * m.r[0].y + p.y * m.r[1].y + p.z * m.r[2].y + m.r[3].y,
                p.x * m.r[0].z + p.y * m.r[1].z + p.z * m.r[2].z + m.r[3].z,
                p.x * m.r[0].w + p.y * m.r[1].w + p.z * m.r[2].w + m.r[3].w};
}

// x·r0 + y·r1 + z·r2 + w·r3.
Vec4 Transform4(const Vec4& p, const Matrix44& m)
{
    return Vec4{p.x * m.r[0].x + p.y * m.r[1].x + p.z * m.r[2].x + p.w * m.r[3].x,
                p.x * m.r[0].y + p.y * m.r[1].y + p.z * m.r[2].y + p.w * m.r[3].y,
                p.x * m.r[0].z + p.y * m.r[1].z + p.z * m.r[2].z + p.w * m.r[3].z,
                p.x * m.r[0].w + p.y * m.r[1].w + p.z * m.r[2].w + p.w * m.r[3].w};
}

// A column of a row-major matrix.
Vec4 Column(const Matrix44& m, int j)
{
    const float* f = &m.r[0].x;
    return Vec4{f[j], f[4 + j], f[8 + j], f[12 + j]};
}

// -(a·sa + b·sb), scaled by one over its normal's length.
void SetPlane(float* out, const Vec4& a, float sa, const Vec4& b, float sb)
{
    out[0] = -(a.x * sa + b.x * sb);
    out[1] = -(a.y * sa + b.y * sb);
    out[2] = -(a.z * sa + b.z * sb);
    out[3] = -(a.w * sa + b.w * sb);
    const float s = 1.0f / std::sqrt(out[2] * out[2] + (out[0] * out[0] + out[1] * out[1]));
    for (int i = 0; i < 4; ++i)
        out[i] *= s;
}

// An off-centre orthographic projection whose depth runs from far to near.
Matrix44 OrthoOffCenter(float left, float right, float bottom, float top, float nearZ, float farZ)
{
    const float w = right - left;
    const float h = top - bottom;
    const float zs = 1.0f / (nearZ - farZ);
    return Matrix44{{{2.0f / w, 0.0f, 0.0f, 0.0f},
                     {0.0f, 2.0f / h, 0.0f, 0.0f},
                     {0.0f, 0.0f, zs, 0.0f},
                     {-(left + right) / w, -(bottom + top) / h, -farZ * zs, 1.0f}}};
}

// The double rounding the Xbox does through fctid.
float RoundDown4(float v, double bias)
{
    return static_cast<float>(std::nearbyint(static_cast<double>(v * 0.25f) + bias)) * 4.0f;
}

LevelScript* BufferScript(const RendererFrameBuffer* buffer)
{
    GameWorld* world = buffer->world;
    if (!world && g_currentWorldSlot)
        world = g_currentWorldSlot->world;
    if (world)
        return &world->level->script;
    return Level_CurrentScript();
}
} // namespace

// 0x821D8CF0. The six planes of the matrix's clip volume, each normalised.
void Frustum_ExtractPlanesFromMatrix(const Matrix44* matrix, Frustum* out)
{
    const Vec4 c0 = Column(*matrix, 0);
    const Vec4 c1 = Column(*matrix, 1);
    const Vec4 c2 = Column(*matrix, 2);
    const Vec4 c3 = Column(*matrix, 3);
    SetPlane(out->planes[0], c0, 1.0f, c3, 1.0f);
    SetPlane(out->planes[1], c3, 1.0f, c0, -1.0f);
    SetPlane(out->planes[3], c1, 1.0f, c3, 1.0f);
    SetPlane(out->planes[2], c3, 1.0f, c1, -1.0f);
    SetPlane(out->planes[5], c2, 1.0f, c2, 0.0f);
    SetPlane(out->planes[4], c3, 1.0f, c2, -1.0f);
}

// 0x822091F8
void Frustum_FromViewProjection(const Matrix44& view, const Matrix44& projection, Frustum* out)
{
    const Matrix44 viewProjection = Matrix44_Multiply(view, projection);
    Frustum_ExtractPlanesFromMatrix(&viewProjection, out);
    for (int i = 0; i < 6; ++i)
        out->planes[i][3] = -out->planes[i][3];
}

// 0x821CECD0. Fills the buffer for the frame: views, light, avatar box, shadow cascades and tile, water heights,
// the players' rides and the changed lights.
void RendererFrameBuffer_Fill(RendererFrameBuffer* buffer, GameWorld* world,
                                      RendererLights* lights)
{
    buffer->world = world;
    RendererFrameBuffer_SetUpViews(buffer);

    GameWorld* const current = buffer->world;
    buffer->boneSlot = static_cast<int32_t>(current->frameIndex);
    buffer->drawListIndex = current->bufferIndex;
    buffer->ambientColour = g_environmentConstants.ambientColor;
    buffer->lightDirection = g_environmentConstants.lightDirection;
    buffer->lightColour = g_environmentConstants.lightColor;
    buffer->secondLightDirection = g_environmentConstants.secondLightDirection;
    buffer->secondLightColour = g_environmentConstants.secondLightColor;
    const WorldEnvironment* const environment = current->environment;
    const WorldEnvironmentRecord& record = environment->records[environment->recordIndex];
    for (int i = 0; i < 5; ++i)
        buffer->bloomSettings[i] = record.bloomValues[i];
    buffer->bloomTint = record.bloomTint;

    if (const auto* const avatar = static_cast<const Entity*>(current->background))
    {
        buffer->avatarCentre = TransformPoint(avatar->sphereCentre, avatar->transform);
        buffer->avatarRadius = avatar->modelScale * avatar->sphereRadius * avatar->scaleZ;
        Entity_GetScaledLocalBox(avatar, &buffer->avatarLow, &buffer->avatarHigh);
    }
    else
    {
        buffer->avatarCentre = Vec4{};
        buffer->avatarRadius = 1000.0f;
        buffer->avatarLow = Vec4{-1000.0f, -1000.0f, -1000.0f, 0.0f};
        buffer->avatarHigh = Vec4{1000.0f, 1000.0f, 1000.0f, 0.0f};
    }

    RendererFrameBuffer_SetUpCascades(buffer);
    RendererFrameBuffer_ChooseShadowTile(buffer);

    for (int viewport = 0; viewport < kViewportCount; ++viewport)
    {
        const Camera* const camera = g_viewportCameras[viewport];
        if (!camera)
            continue;
        buffer->mirrorPoints[viewport] = camera->lookAt;
        const Vec4 point = camera->lookAt;
        float height;
        if (buffer->world->water && LevelWater_GetHeight(buffer->world->water, &point.x, &height, nullptr, 0))
            buffer->mirrorPoints[viewport].y = height;
    }

    buffer->time = buffer->world->clock.renderTime;
    RendererFrameBuffer_SetUpPlayers(buffer);
    for (RendererWorkerStats& entry : buffer->workerStats)
    {
        entry.splitsView = g_notDrawingMovie;
        entry.indicesDrawn = 0;
        entry.drawCalls = 0;
        entry.poolBytesUsed = 0;
    }
    RendererLightChanges_Collect(&buffer->lightChanges, world, lights);
    buffer->drawScale = 26.0f;
}

// 0x821E0BE8. Per viewport with a camera: runs its camera, then keeps the view, projection, the two biased
// projections, the frustum and the viewport.
void RendererFrameBuffer_SetUpViews(RendererFrameBuffer* buffer)
{
    int32_t cameras = 0;
    for (Camera* camera : g_viewportCameras)
    {
        if (camera)
            ++cameras;
    }
    buffer->cameraCount = cameras;

    // Scale y and move it down, or up, to the half of the target the pass draws to; 1.875 on the Xbox.
    const float share = static_cast<float>(g_displaySettings.height) / static_cast<float>(g_tileHeight);
    const Matrix44 bias1{{{1.0f, 0.0f, 0.0f, 0.0f}, {0.0f, share, 0.0f, 0.0f}, {0.0f, 0.0f, 1.0f, 0.0f},
                          {0.0f, 1.0f - share, 0.0f, 1.0f}}};
    const Matrix44 bias2{{{1.0f, 0.0f, 0.0f, 0.0f}, {0.0f, share, 0.0f, 0.0f}, {0.0f, 0.0f, 1.0f, 0.0f},
                          {0.0f, 3.0f - share, 0.0f, 1.0f}}};

    for (int viewport = 0; viewport < kViewportCount; ++viewport)
    {
        RendererViewFrame& frame = buffer->views[viewport];
        Camera* const camera = g_viewportCameras[viewport];
        if (!camera)
        {
            frame.isStarted = 0;
            continue;
        }
        frame.isStarted = 1;
        GameWorld* const world = buffer->world;
        if (Camera_MakeCurrent(world, viewport, camera, 1))
            Camera_FitDepthToWorld(world, viewport, camera);
        Restart_Begin();
        Viewport_ApplyAspect();
        Restart_Finish();

        frame.eye = g_currentCamera ? g_currentCamera->position : Vec4{};
        frame.view = g_viewMatrix;
        frame.projection = g_projectionMatrix;
        int32_t mode = static_cast<int32_t>(g_currentCamera->aspectMode);
        if (mode == 3)
            mode = g_displayAspectMode;
        Camera_FovFromFocalLength(mode, &frame.fieldOfView, g_currentCamera->focalLength);
        frame.aspect = Viewport_GetCameraAspect();
        frame.nearPlane = g_currentCamera->nearPlane;
        frame.farPlane = g_currentCamera->farPlane;
        Viewport_ApplyAspect();
        std::memcpy(&frame.viewport, &g_currentViewport, sizeof(D3DViewport));

        Frustum_FromViewProjection(frame.view, frame.projection, &frame.frustum);
        frame.firstBiasedProjection = Matrix44_Multiply(frame.projection, bias1);
        frame.secondBiasedProjection = Matrix44_Multiply(frame.projection, bias2);
        const Matrix44 viewProjection = Matrix44_Multiply(frame.view, frame.firstBiasedProjection);
        Frustum planes;
        Frustum_ExtractPlanesFromMatrix(&viewProjection, &planes);
        frame.biasedPlane = Vec4{planes.planes[3][0], planes.planes[3][1], planes.planes[3][2], planes.planes[3][3]};
    }
}

// 0x821C7908. Per viewport with a camera: where each cascade starts, from the camera's distance to its target
// clamped to the world's range, then the cascades.
void RendererFrameBuffer_SetUpCascades(RendererFrameBuffer* buffer)
{
    const GameWorld* const world = buffer->world;
    for (int viewport = 0; viewport < kViewportCount; ++viewport)
    {
        const Camera* const camera = g_viewportCameras[viewport];
        if (!camera)
            continue;
        ShadowCascade* const cascades = buffer->cascades[viewport];
        const float dx = camera->position.x - camera->lookAt.x;
        const float dy = camera->position.y - camera->lookAt.y;
        const float dz = camera->position.z - camera->lookAt.z;
        const float length = std::sqrt(dx * dx + dy * dy + dz * dz);
        cascades[0].startDistance = g_currentCamera->nearPlane;
        float distance = length - world->shadowDistanceLow >= 0.0f ? length : world->shadowDistanceLow;
        distance = distance - world->shadowDistanceHigh >= 0.0f ? world->shadowDistanceHigh : distance;
        cascades[1].startDistance = distance * world->shadowScaleLow;
        cascades[2].startDistance = distance * world->shadowScaleHigh;
        RendererFrameBuffer_FitViewportCascades(buffer, viewport);
        for (int i = 0; i < kCascadeCount; ++i)
        {
            cascades[i].unk90 = 1.0f;
            cascades[i].shadowConstant = world->shadowBiases[i];
        }
    }
}

// 0x822479D8. The viewport's three cascades: the first two fit the view between their starts, the last the
// avatar's box.
void RendererFrameBuffer_FitViewportCascades(RendererFrameBuffer* buffer, int32_t viewport)
{
    const RendererViewFrame& frame = buffer->views[viewport];
    ShadowCascade* const cascades = buffer->cascades[viewport];
    for (int i = 0; i < kCascadeCount; ++i)
    {
        ShadowCascade& cascade = cascades[i];
        if (i == 2)
        {
            cascade.view = Shadow_GetLightView(buffer->avatarRadius, buffer->lightDirection);
            cascade.projection = Shadow_GetBoxProjection(cascade.view, buffer->avatarLow, buffer->avatarHigh);
        }
        else
        {
            Shadow_GetCascadeMatrices(frame.view, frame.fieldOfView, frame.aspect, buffer->avatarRadius, cascade.startDistance,
                                 cascades[i + 1].startDistance, buffer->lightDirection, buffer->avatarLow, buffer->avatarHigh, &cascade.view,
                                 &cascade.projection);
        }
        cascade.eye = Matrix_Inverse(cascade.view).r[3];
        Frustum_FromViewProjection(cascade.view, cascade.projection, &cascade.frustum);
    }
}

// 0x823ACF20. The light's view: from the direction scaled back by the distance, along the same line.
Matrix44 Shadow_GetLightView(float distance, const Vec4& direction)
{
    const Vec4 eye{direction.x * -distance, direction.y * -distance, direction.z * -distance,
                   direction.w * -distance};
    return Matrix44_LookTo(eye, eye, Vec4{0.0f, 0.0f, 1.0f, 0.0f});
}

// 0x823AD268. An orthographic projection around the box as the light's view sees it.
Matrix44 Shadow_GetBoxProjection(const Matrix44& view, const Vec4& min, const Vec4& max)
{
    Vec4 lo;
    Vec4 hi;
    Matrix44_TransformAabb(view, min, max, &lo, &hi);
    return OrthoOffCenter(lo.x, hi.x, lo.y, hi.y, lo.z, hi.z);
}

// 0x82200118
void Shadow_GetCascadeMatrices(const Matrix44& view, float fov, float aspect, float distance, float nearZ, float farZ,
                          const Vec4& direction, const Vec4& min, const Vec4& max, Matrix44* outView,
                          Matrix44* outProjection)
{
    const Matrix44 inverse = Matrix_Inverse(view);
    *outView = Shadow_GetLightView(distance, direction);
    *outProjection = Shadow_GetSliceProjection(inverse, *outView, fov, aspect, nearZ, farZ, min, max);
}

// 0x823AD928. The view's far and near corners, then the points on its axis at both distances, moved into the
// light's space.
void Shadow_GetSliceCorners(const Matrix44& inverseView, const Matrix44& lightView, float fov, float aspect, float nearZ,
                          float farZ, Vec4* points)
{
    float s;
    float c;
    Math_SinCos(fov * 0.0174532920f * 0.5f, &s, &c);
    const float t = s / c;
    const float ys[2] = {t * farZ, t * nearZ};
    const float xs[2] = {t * aspect * farZ, t * aspect * nearZ};
    const float zs[2] = {-farZ, -nearZ};
    for (int i = 0; i < 2; ++i)
    {
        points[i * 4 + 0] = Vec4{-xs[i], -ys[i], zs[i], 1.0f};
        points[i * 4 + 1] = Vec4{xs[i], -ys[i], zs[i], 1.0f};
        points[i * 4 + 2] = Vec4{xs[i], ys[i], zs[i], 1.0f};
        points[i * 4 + 3] = Vec4{-xs[i], ys[i], zs[i], 1.0f};
    }
    points[8] = Vec4{0.0f, 0.0f, -nearZ, 1.0f};
    points[9] = Vec4{0.0f, 0.0f, -farZ, 1.0f};
    for (int i = 0; i < 10; ++i)
        points[i] = Transform4(Transform4(points[i], inverseView), lightView);
}

// 0x823ACFA8. An orthographic projection around the view's slice, its sides snapped to fours.
Matrix44 Shadow_GetSliceProjection(const Matrix44& inverseView, const Matrix44& lightView, float fov, float aspect,
                                     float nearZ, float farZ, const Vec4& min, const Vec4& max)
{
    Vec4 points[10];
    Shadow_GetSliceCorners(inverseView, lightView, fov, aspect, nearZ, farZ, points);
    float minX = FLT_MAX;
    float minY = FLT_MAX;
    float maxX = -FLT_MAX;
    float maxY = -FLT_MAX;
    for (const Vec4& p : points)
    {
        minX = std::min(minX, p.x);
        minY = std::min(minY, p.y);
        maxX = std::max(maxX, p.x);
        maxY = std::max(maxY, p.y);
    }
    Vec4 lo;
    Vec4 hi;
    Matrix44_TransformAabb(lightView, min, max, &lo, &hi);
    float minZ = FLT_MAX;
    for (const Vec4& p : points)
        minZ = std::min(minZ, p.z);

    const float left = RoundDown4(minX, -kRoundBias);
    const float right = RoundDown4(maxX, kRoundBias);
    const float bottom = RoundDown4(minY, -kRoundBias);
    const float top = RoundDown4(maxY, kRoundBias);
    return OrthoOffCenter(left, right, bottom, top, minZ, hi.z);
}

// 0x823ACE40. The light's view and one of the 4 by 4 tiles of the avatar's box.
void Shadow_GetTileMatrices(int32_t column, int32_t row, Matrix44* outView, Matrix44* outProjection,
                                      float distance, const Vec4& direction, const Vec4& min, const Vec4& max)
{
    *outView = Shadow_GetLightView(distance, direction);
    *outProjection = Shadow_GetTileProjection(column, row, *outView, min, max);
}

// 0x823AD3A0
Matrix44 Shadow_GetTileProjection(int32_t column, int32_t row, const Matrix44& lightView, const Vec4& min,
                                          const Vec4& max)
{
    Vec4 lo;
    Vec4 hi;
    Matrix44_TransformAabb(lightView, min, max, &lo, &hi);
    const float qx = (hi.x - lo.x) * 0.25f;
    const float qy = (hi.y - lo.y) * 0.25f;
    const float bottom = static_cast<float>(row) * qy + lo.y;
    const float top = static_cast<float>(row + 1) * qy + lo.y;
    const float left = static_cast<float>(column) * qx + lo.x;
    const float right = static_cast<float>(column + 1) * qx + lo.x;
    return OrthoOffCenter(left, right, bottom, top, lo.z, hi.z);
}

// 0x822519E0
void Shadow_GetFarTileMatrices(const Matrix44& view, float fov, float aspect, float distance, float farZ,
                                      const Vec4& direction, const Vec4& min, const Vec4& max, Matrix44* outView,
                                      Matrix44* outProjection, int32_t* outX, int32_t* outY)
{
    const Matrix44 inverse = Matrix_Inverse(view);
    *outView = Shadow_GetLightView(distance, direction);
    *outProjection =
        Shadow_GetFarTileProjection(inverse, *outView, fov, aspect, farZ, min, max, outX, outY);
}

// 0x823AD560. A quarter of the avatar's box centred on the view's far plane, snapped to 64 texels of a 2048 map;
// outX and outY get where its 512-texel tile sits.
Matrix44 Shadow_GetFarTileProjection(const Matrix44& inverseView, const Matrix44& lightView, float fov,
                                          float aspect, float farZ, const Vec4& min, const Vec4& max, int32_t* outX,
                                          int32_t* outY)
{
    Vec4 lo;
    Vec4 hi;
    Matrix44_TransformAabb(lightView, min, max, &lo, &hi);
    const float qx = (hi.x - lo.x) * 0.25f;
    const float qy = (hi.y - lo.y) * 0.25f;

    Vec4 points[10];
    Shadow_GetSliceCorners(inverseView, lightView, fov, aspect, farZ, farZ, points);
    float minX = FLT_MAX;
    float minY = FLT_MAX;
    float maxX = -FLT_MAX;
    float maxY = -FLT_MAX;
    for (const Vec4& p : points)
    {
        minX = std::min(minX, p.x);
        minY = std::min(minY, p.y);
        maxX = std::max(maxX, p.x);
        maxY = std::max(maxY, p.y);
    }
    const float cx = (maxX + minX) * 0.5f;
    const float cy = (maxY + minY) * 0.5f;
    const float sx = std::min(std::max(cx - qx * 0.5f, lo.x), hi.x);
    const float sy = std::min(std::max(cy - qy * 0.5f, lo.y), hi.y);
    const float u = std::clamp((sx - lo.x) / (hi.x - lo.x), 0.0f, 1.0f);
    const float v = std::clamp((sy - lo.y) / (hi.y - lo.y), 0.0f, 1.0f);

    const float a = static_cast<float>(
                        std::nearbyint(static_cast<double>(u * kShadowMapSize * (1.0f / 64.0f)) - kRoundBias)) *
                    64.0f;
    const float b = static_cast<float>(
                        std::nearbyint(static_cast<double>(v * kShadowMapSize * (1.0f / 64.0f)) - kRoundBias)) *
                    64.0f;
    const float overX = std::max(a + kShadowTileSize - kShadowMapSize, 0.0f);
    const float overY = std::max(b + kShadowTileSize - kShadowMapSize, 0.0f);
    *outX = static_cast<int32_t>(a - overX);
    *outY = static_cast<int32_t>(kShadowMapSize - ((b - overY) + kShadowTileSize));

    const float bottom = (hi.y - lo.y) * (b - overY) * (1.0f / kShadowMapSize) + lo.y;
    const float left = (hi.x - lo.x) * (a - overX) * (1.0f / kShadowMapSize) + lo.x;
    return OrthoOffCenter(left, qx + left, bottom, qy + bottom, lo.z, hi.z);
}

// 0x821CEB30. The shadow tile for the frame: while the world's drawsShadowTiles is set, the next of the 16 over
// the avatar's box, else in state 1 with drawsFarShadowTile set the one under the first view's far cascade.
void RendererFrameBuffer_ChooseShadowTile(RendererFrameBuffer* buffer)
{
    GameWorld* const world = buffer->world;
    ShadowTile& tile = buffer->shadowTile;
    if (world->drawsShadowTiles)
    {
        tile.isDrawn = 1;
        tile.isRefresh = 1;
        int32_t column = world->shadowTileColumn;
        int32_t row = world->shadowTileRow;
        tile.row = row;
        tile.column = column;
        tile.mapX = column << 9;
        tile.mapY = (3 - row) << 9;
        Shadow_GetTileMatrices(column, row, &tile.view, &tile.projection, buffer->avatarRadius, buffer->lightDirection,
                                         buffer->avatarLow, buffer->avatarHigh);
        ++column;
        if (column >= 4)
        {
            column = 0;
            ++row;
        }
        if (row >= 4)
        {
            row = 0;
            world->drawsShadowTiles = 0;
        }
        world->shadowTileColumn = column;
        world->shadowTileRow = row;
    }
    else
    {
        const RendererViewFrame& frame = buffer->views[0];
        tile.isDrawn = world->state == 1 && world->drawsFarShadowTile != 0;
        tile.isRefresh = 0;
        Shadow_GetFarTileMatrices(frame.view, frame.fieldOfView, frame.aspect, buffer->avatarRadius,
                                         buffer->cascades[0][2].startDistance, buffer->lightDirection, buffer->avatarLow, buffer->avatarHigh,
                                         &tile.view, &tile.projection, &tile.mapX, &tile.mapY);
    }
    Frustum_FromViewProjection(tile.view, tile.projection, &tile.frustum);
}

// 0x821D37E8. Per local player slot: what its player rides, or the entity it follows, or what the replaying script
// follows. The Xbox doesn't check the script's world for level, nor the followed entity.
void RendererFrameBuffer_SetUpPlayers(RendererFrameBuffer* buffer)
{
    for (int32_t slot = 0; slot < kViewportCount; ++slot)
    {
        RendererPlayer& entry = buffer->players[slot];
        entry.radius = 0.1f;
        entry.isMultiplayer = g_isOnline;
        entry.speed = 0.0f;
        entry.rideSize = 0.0f;
        entry.point = Vec4{};

        const Profile* const player = Session_GetLocalPlayerInSlot(slot, false);
        if (!player)
            continue;
        GameWorld* const world = buffer->world;
        LevelScript* const script = BufferScript(buffer);
        const bool replaying = script && script->isReplay;

        const Entity* entity = nullptr;
        bool ride = false;
        if (replaying)
        {
            if (script->isRiding)
            {
                entity = script->ride;
                ride = true;
            }
            else
            {
                entity = script->followedEntity;
            }
        }
        else if (!player->isAI && static_cast<uint32_t>(player->padIndex) < 4)
        {
            const Entity* const followed = world->players[player->padIndex].entity;
            if (followed)
            {
                if (followed->ride)
                {
                    entity = followed->ride;
                    ride = true;
                }
                else
                {
                    entity = followed;
                }
            }
        }
        if (!entity)
            continue;

        Vec4 point = entity->capsuleBase;
        point.y += entity->capsuleHeight * 0.5f;
        entry.point = TransformPoint(point, entity->transform);
        entry.radius = entity->sphereRadius * entity->modelScale * entity->scaleZ;
        entry.speed = replaying ? 3.0f : world->players[player->padIndex].groundSpeed;
        entry.rideSize = ride ? entity->capsuleRadius * entity->modelScale * entity->scaleZ : 0.0f;
    }
}

// 0x8237A4A8. Under the renderer's lock: the in-use lights that changed go to the light list, and the handles of
// the renderer's sorted list that aren't in-use lights go to the handle list.
void RendererLightChanges_Collect(RendererLightChanges* lists, GameWorld* world,
                                      RendererLights* lights)
{
    ScopedRecursiveLock lock(&lights->lock);
    lists->handlesEnd = lists->knownHandles;
    lists->handleCount = 0;
    lists->lightsEnd = lists->changedLights;
    lists->lightCount = 0;

    const RendererLightNode* const sentinel = &lights->head;
    const RendererLightNode* node = lights->head.nextAtLevel[0];
    WorldEnvironment* const environment = world->environment;
    for (int32_t i = 0; i < kLightCount; ++i)
    {
        const uint32_t entry = static_cast<uint32_t>(environment->lightOfHandle[i]);
        WorldEnvironmentLight* const light =
            entry < static_cast<uint32_t>(environment->lightCount) ? &environment->lights[entry] : nullptr;
        if (light && light->isOn)
        {
            if (light->hasChanged)
            {
                ChangedLight item;
                ShaderLight& data = item.light;
                data.position[0] = light->position.x;
                data.position[1] = light->position.y;
                data.position[2] = light->position.z;
                data.colour[0] = light->color.x;
                data.colour[1] = light->color.y;
                data.colour[2] = light->color.z;
                float radius = light->radius;
                if (radius <= light->innerRadius)
                    radius = light->innerRadius * 2.01f;
                const float range = radius - light->innerRadius;
                data.direction[0] = light->direction.x;
                data.direction[1] = light->direction.y;
                data.direction[2] = light->direction.z;
                item.handle = i;
                data.coneCosine = light->coneCosine;
                data.radiusOverRange = radius / range;
                data.inverseRange = 1.0f / range;
                *RendererLightChanges_AddLight(lists) = item;
                light->hasChanged = 0;
            }
        }
        else if (node != sentinel && node->handle == i)
        {
            if (lists->handlesEnd == lists->handlesCapacityEnd)
            {
                const int32_t count = static_cast<int32_t>(lists->handlesEnd - lists->knownHandles);
                const int32_t capacity = lists->handleGrowth + count;
                const uint32_t size = static_cast<uint32_t>(capacity) * sizeof(int32_t);
                auto* const block = static_cast<int32_t*>(lists->knownHandles ? Mem_Realloc(lists->knownHandles, size)
                                                                         : Mem_Alloc(size));
                lists->knownHandles = block;
                lists->handlesEnd = block + count;
                lists->handlesCapacityEnd = block + capacity;
            }
            *lists->handlesEnd++ = i;
            ++lists->handleCount;
        }
        if (node != sentinel && node->handle == i)
            node = node->nextAtLevel[0];
    }
}

// 0x8237BAC0. A new light at the list's end, grown by lightGrowth when full; its first word is cleared.
ChangedLight* RendererLightChanges_AddLight(RendererLightChanges* lists)
{
    if (lists->lightsEnd == lists->lightsCapacityEnd)
    {
        const int32_t count = static_cast<int32_t>(lists->lightsEnd - lists->changedLights);
        const int32_t capacity = lists->lightGrowth + count;
        const uint32_t size = static_cast<uint32_t>(capacity) * sizeof(ChangedLight);
        auto* const block = static_cast<ChangedLight*>(
            lists->changedLights ? Mem_Realloc(lists->changedLights, size) : Mem_Alloc(size));
        lists->changedLights = block;
        lists->lightsEnd = block + count;
        lists->lightsCapacityEnd = block + capacity;
    }
    ChangedLight* const item = lists->lightsEnd++;
    ++lists->lightCount;
    if (item)
        item->handle = 0;
    return item;
}
