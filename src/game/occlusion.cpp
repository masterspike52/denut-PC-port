#include "game/occlusion.h"

#include <algorithm>
#include <bit>
#include <cmath>
#include <cstring>
#include <mutex>
#include <unordered_map>
#include <utility>

#include "assets/asset_data.h"
#include "game/render_frame.h"
#include "game/render_spatial.h"
#include "render/kept_models.h"

namespace
{
constexpr float kNearest = 0.1f;     // in metres, where triangles are cut off
constexpr float kMargin = 1.01f;     // how much farther away than the level something has to be
constexpr float kLeastAcross = 0.5f; // in pixels; thinner triangles are the likes of fences, with gaps that aren't seen
constexpr float kLeastSize = 0.02f;  // a model's radius over its distance
constexpr float kLeastRadius = 1.0f; // in metres
constexpr size_t kMostTriangles = 16000;    // in a sketch
constexpr uint32_t kMostNewIndices = 60000; // that a thread makes meshes from in a frame

using Place = std::array<float, 3>;

float FloatOfHalf(uint16_t half)
{
    const uint32_t sign = (half & 0x8000u) << 16;
    const uint32_t rest = half & 0x7FFFu;
    if (rest >= 0x7C00)
        return std::bit_cast<float>(sign | 0x7F800000u | (rest & 0x3FF) << 13);
    if (rest < 0x400)
        return (sign ? -1.0f : 1.0f) * static_cast<float>(rest) * 0x1p-24f;
    return std::bit_cast<float>(sign | ((rest << 13) + 0x38000000u));
}

struct PlaceHash
{
    size_t operator()(const Place& place) const
    {
        uint64_t hash = 0;
        for (const float part : place)
            hash = (hash ^ std::bit_cast<uint32_t>(part)) * 0x9E3779B97F4A7C15ull;
        return static_cast<size_t>(hash ^ (hash >> 32));
    }
};

struct MeshSource
{
    const uint8_t* vertices;
    const uint8_t* indices;
    uint32_t vertexBytes;
    uint32_t stride;
    uint32_t indexSize;
    uint32_t indexCount;
    bool isWhole; // the places are whole floats, not halves
};

std::shared_ptr<const ModelMesh> MakeMesh(const MeshSource& source)
{
    const uint32_t stride = source.stride;
    const uint32_t vertexCount = stride ? source.vertexBytes / stride : 0;
    auto mesh = std::make_shared<ModelMesh>();
    std::unordered_map<Place, uint32_t, PlaceHash> known;
    std::vector<uint32_t> points(vertexCount, UINT32_MAX);
    const auto pointOf = [&](uint32_t vertex)
    {
        if (points[vertex] != UINT32_MAX)
            return points[vertex];
        Place place;
        const uint8_t* const at = source.vertices + size_t{vertex} * stride;
        if (source.isWhole)
        {
            std::memcpy(place.data(), at, sizeof(place));
        }
        else
        {
            uint16_t halves[3];
            std::memcpy(halves, at, sizeof(halves));
            std::transform(std::begin(halves), std::end(halves), place.begin(), FloatOfHalf);
        }
        const auto [found, isNew] = known.try_emplace(place, static_cast<uint32_t>(mesh->points.size()));
        if (isNew)
            mesh->points.push_back(place);
        return points[vertex] = found->second;
    };
    for (uint32_t i = 0; i + 3 <= source.indexCount; i += 3)
    {
        std::array<uint32_t, 3> triangle;
        for (uint32_t j = 0; j < 3; ++j)
        {
            uint32_t vertex = 0;
            std::memcpy(&vertex, source.indices + size_t{i + j} * source.indexSize, source.indexSize);
            if (vertex >= vertexCount)
                return nullptr;
            triangle[j] = pointOf(vertex);
        }
        if (triangle[0] != triangle[1] && triangle[1] != triangle[2] && triangle[2] != triangle[0])
            mesh->triangles.push_back(triangle);
    }
    if (mesh->points.empty())
        return nullptr;

    mesh->low = mesh->high = mesh->points.front();
    for (const Place& place : mesh->points)
    {
        for (size_t i = 0; i < place.size(); ++i)
        {
            mesh->low[i] = std::min(mesh->low[i], place[i]);
            mesh->high[i] = std::max(mesh->high[i], place[i]);
        }
    }
    return mesh;
}

// One that another thread makes, for a model whose data isn't in memory any more.
struct ComingMesh
{
    std::shared_ptr<const ModelMesh> mesh;
    uint64_t frame = 0; // when it was asked for last
    bool isDone = false;
};

// Each thread and each of a model's materials would have its own otherwise.
struct Meshes
{
    std::mutex mutex;
    std::unordered_map<uint64_t, std::weak_ptr<const ModelMesh>> all;
    std::unordered_map<uint64_t, ComingMesh> coming;
    size_t sweepAt = 1024;

    // With the mutex held.
    void Add(uint64_t key, const std::shared_ptr<const ModelMesh>& mesh)
    {
        if (all.size() > sweepAt)
        {
            std::erase_if(all, [](const auto& each) { return each.second.expired(); });
            sweepAt = std::max<size_t>(1024, 2 * all.size());
        }
        all[key] = mesh;
    }
};

Meshes& TheMeshes()
{
    static Meshes& meshes = *new Meshes; // never destroyed, as the workers may still draw
    return meshes;
}

// Null until it's made, and also when it can't be, which isFinal says.
std::shared_ptr<const ModelMesh> FindComing(uint64_t key, const MeshSource& source, bool* isFinal)
{
    Meshes& meshes = TheMeshes();
    const uint64_t now = render::KeptFrame();
    {
        const std::lock_guard lock(meshes.mutex);
        const auto [found, isNew] = meshes.coming.try_emplace(key);
        found->second.frame = now;
        if (!isNew)
        {
            *isFinal = found->second.isDone;
            if (!found->second.isDone)
                return nullptr;
            const std::shared_ptr<const ModelMesh> mesh = std::move(found->second.mesh);
            meshes.coming.erase(found);
            if (mesh)
                meshes.Add(key, mesh);
            return mesh;
        }
        // What was asked for and has left the view since would stay for good.
        std::erase_if(meshes.coming, [&](const auto& each)
                      { return each.second.isDone && now - each.second.frame > render::kKeptFrames; });
    }
    *isFinal = false;
    assets::AssetData_Copy(source.vertices,
                           [key, source](const assets::AssetCopy& copy)
                           {
                               MeshSource from = source;
                               from.vertices = copy.Find(source.vertices, source.vertexBytes);
                               from.indices = copy.Find(source.indices, size_t{source.indexCount} * source.indexSize);
                               std::shared_ptr<const ModelMesh> mesh;
                               if (from.vertices && from.indices)
                                   mesh = MakeMesh(from);
                               Meshes& all = TheMeshes();
                               const std::lock_guard lock(all.mutex);
                               if (const auto asked = all.coming.find(key); asked != all.coming.end())
                               {
                                   asked->second.mesh = std::move(mesh);
                                   asked->second.isDone = true;
                               }
                           });
    return nullptr;
}

ClipPoint ToClip(const Place& p, const Matrix44& m)
{
    return {p[0] * m.r[0].x + p[1] * m.r[1].x + p[2] * m.r[2].x + m.r[3].x,
            p[0] * m.r[0].y + p[1] * m.r[1].y + p[2] * m.r[2].y + m.r[3].y,
            p[0] * m.r[0].w + p[1] * m.r[1].w + p[2] * m.r[2].w + m.r[3].w};
}
} // namespace

std::shared_ptr<const ModelMesh> ModelMesh_Find(const render::KeptModel& model, uint32_t indexCount, bool* isFinal)
{
    const render::ModelVertexData& vertex = model.vertexData.data;
    const uint32_t indexSize = model.indices.indexSize;
    *isFinal = true;
    if (vertex.bones != render::kNoModelNumber || vertex.push != render::kNoModelNumber || vertex.lean != 0.0f ||
        vertex.duck != 0.0f || vertex.depthOffset != 0.0f || !model.vertices.data || !model.indices.data ||
        (indexSize != 2 && indexSize != 4) || indexCount > model.indices.size / indexSize)
        return nullptr;

    const uint64_t key = uint64_t{model.vertices.revision} << 32 | model.indices.revision;
    Meshes& meshes = TheMeshes();
    {
        const std::lock_guard lock(meshes.mutex);
        const auto found = meshes.all.find(key);
        if (found != meshes.all.end())
        {
            if (std::shared_ptr<const ModelMesh> mesh = found->second.lock())
                return mesh;
        }
    }
    const MeshSource source = {model.vertices.data, model.indices.data, model.vertices.size, vertex.stride,
                               indexSize,           indexCount,         vertex.wholeFloats != 0};
    const assets::AssetDataUse vertices(source.vertices, false);
    const assets::AssetDataUse indices(source.indices, false);
    if (!vertices.IsThere() || !indices.IsThere())
        return FindComing(key, source, isFinal);
    thread_local uint64_t frame = 0;
    thread_local uint32_t made = 0;
    if (const uint64_t now = render::KeptFrame(); std::exchange(frame, now) != now)
        made = 0;
    if (made && made + indexCount > kMostNewIndices)
    {
        *isFinal = false;
        return nullptr;
    }
    made += indexCount;
    std::shared_ptr<const ModelMesh> mesh = MakeMesh(source);
    if (!mesh)
        return nullptr;
    const std::lock_guard lock(meshes.mutex);
    meshes.Add(key, mesh);
    return mesh;
}

void DepthSketch::Begin(const Matrix44& viewProjection)
{
    m_toScreen = viewProjection;
    m_drawn.assign(size_t{kWidth} * kHeight, 0.0f);
    m_nearness.resize(m_drawn.size());
    m_isEmpty = true;
}

void DepthSketch::Draw(const OccluderDraw& draw)
{
    const ModelMesh& mesh = *draw.mesh;
    const Matrix44 toScreen = Matrix44_Multiply(draw.toWorld, m_toScreen);
    m_clip.resize(mesh.points.size());
    for (size_t i = 0; i < mesh.points.size(); ++i)
        m_clip[i] = ToClip(mesh.points[i], toScreen);
    for (const auto& [a, b, c] : mesh.triangles)
    {
        const ClipPoint corners[3] = {m_clip[a], m_clip[b], m_clip[c]};
        const auto areAll = [&](const auto& isOut) { return isOut(corners[0]) && isOut(corners[1]) && isOut(corners[2]); };
        if (areAll([](const ClipPoint& p) { return p.w < kNearest; }) ||
            areAll([](const ClipPoint& p) { return p.x > p.w; }) ||
            areAll([](const ClipPoint& p) { return p.x < -p.w; }) ||
            areAll([](const ClipPoint& p) { return p.y > p.w; }) || areAll([](const ClipPoint& p) { return p.y < -p.w; }))
            continue;
        DrawClipped(corners, draw.showsFronts, draw.showsBacks);
    }
    m_isEmpty = false;
}

void DepthSketch::DrawClipped(const ClipPoint (&corners)[3], bool showsFronts, bool showsBacks)
{
    Point points[4];
    uint32_t count = 0;
    const auto add = [&](const ClipPoint& p)
    {
        const float nearness = 1.0f / p.w;
        points[count++] = {(p.x * nearness * 0.5f + 0.5f) * static_cast<float>(kWidth),
                           (0.5f - p.y * nearness * 0.5f) * static_cast<float>(kHeight), nearness};
    };
    for (uint32_t i = 0; i < 3; ++i)
    {
        const ClipPoint& from = corners[i];
        const ClipPoint& to = corners[(i + 1) % 3];
        if (from.w >= kNearest)
            add(from);
        if ((from.w >= kNearest) == (to.w >= kNearest))
            continue;
        const float share = (kNearest - from.w) / (to.w - from.w);
        add({from.x + (to.x - from.x) * share, from.y + (to.y - from.y) * share, kNearest});
    }
    for (uint32_t i = 2; i < count; ++i)
        DrawTriangle(points[0], points[i - 1], points[i], showsFronts, showsBacks);
}

// Pixels whose middle is inside. Each row looks at another place across, or evenly spaced gaps could all fall between.
void DepthSketch::DrawTriangle(const Point& a, Point b, Point c, bool showsFronts, bool showsBacks)
{
    static constexpr float kMiddles[8] = {0.5f, 0.15f, 0.7f, 0.3f, 0.85f, 0.4f, 0.1f, 0.6f};
    float area = (b.x - a.x) * (c.y - a.y) - (c.x - a.x) * (b.y - a.y);
    if (!(area > 0.0f ? showsFronts : showsBacks))
        return;
    const auto rowAfter = [](float y)
    { return static_cast<int32_t>(std::clamp(y, 0.0f, static_cast<float>(kHeight)) + 0.5f); };
    const int32_t first = rowAfter(std::min({a.y, b.y, c.y}));
    const int32_t end = rowAfter(std::max({a.y, b.y, c.y}));
    if (first >= end)
        return;
    if (area < 0.0f)
    {
        std::swap(b, c);
        area = -area;
    }
    const auto square = [](const Point& p, const Point& q)
    { return (p.x - q.x) * (p.x - q.x) + (p.y - q.y) * (p.y - q.y); };
    if (!(area * area > kLeastAcross * kLeastAcross * std::max({square(a, b), square(b, c), square(c, a)})))
        return;

    // The sides are lines down the screen: where it's inside to the right of them or to the left.
    struct Side
    {
        float x, y, slope;
    };
    Side lefts[2];
    Side rights[2];
    uint32_t leftCount = 0;
    uint32_t rightCount = 0;
    const Point* const around[4] = {&a, &b, &c, &a};
    for (uint32_t i = 0; i < 3; ++i)
    {
        const Point& from = *around[i];
        const Point& to = *around[i + 1];
        if (from.y == to.y)
            continue;
        const Side side{from.x, from.y, (to.x - from.x) / (to.y - from.y)};
        if (to.y < from.y)
            lefts[leftCount++] = side;
        else
            rights[rightCount++] = side;
    }

    const float perArea = 1.0f / area;
    const float ab = b.nearness - a.nearness;
    const float ac = c.nearness - a.nearness;
    const float across = (ab * (c.y - a.y) - ac * (b.y - a.y)) * perArea;
    const float down = (ac * (b.x - a.x) - ab * (c.x - a.x)) * perArea;
    const float least = std::min({a.nearness, b.nearness, c.nearness});
    const float farthestInPixel = a.nearness - (std::abs(across) + std::abs(down)) * 0.5f;
    for (int32_t y = first; y < end; ++y)
    {
        const float middle = static_cast<float>(y) + 0.5f;
        const float offset = kMiddles[y % 8];
        float left = 0.0f;
        float right = static_cast<float>(kWidth);
        for (uint32_t i = 0; i < leftCount; ++i)
            left = std::max(left, lefts[i].x + lefts[i].slope * (middle - lefts[i].y));
        for (uint32_t i = 0; i < rightCount; ++i)
            right = std::min(right, rights[i].x + rights[i].slope * (middle - rights[i].y));
        if (!(left < right))
            continue;
        const auto x0 = static_cast<int32_t>(std::ceil(left - offset));
        const int32_t x1 = std::min(static_cast<int32_t>(std::ceil(right - offset)), kWidth);
        const float start = farthestInPixel + down * (middle - a.y) + across * (offset - a.x);
        float* const row = m_drawn.data() + size_t(y) * kWidth;
        for (int32_t x = std::max(x0, 0); x < x1; ++x)
        {
            const float nearness = std::max(start + across * static_cast<float>(x), least);
            row[x] = std::max(row[x], nearness);
        }
    }
}

void DepthSketch::Finish()
{
    if (m_isEmpty)
        return;
    thread_local std::vector<float> across;
    across.resize(m_drawn.size());
    for (int32_t y = 0; y < kHeight; ++y)
    {
        const float* const from = m_drawn.data() + size_t(y) * kWidth;
        float* const to = across.data() + size_t(y) * kWidth;
        to[0] = std::min(from[0], from[1]);
        for (int32_t x = 1; x < kWidth - 1; ++x)
            to[x] = std::min(std::min(from[x - 1], from[x]), from[x + 1]);
        to[kWidth - 1] = std::min(from[kWidth - 2], from[kWidth - 1]);
    }
    for (int32_t y = 0; y < kHeight; ++y)
    {
        const float* const above = across.data() + size_t(std::max(y - 1, 0)) * kWidth;
        const float* const at = across.data() + size_t(y) * kWidth;
        const float* const below = across.data() + size_t(std::min(y + 1, kHeight - 1)) * kWidth;
        float* const to = m_nearness.data() + size_t(y) * kWidth;
        for (int32_t x = 0; x < kWidth; ++x)
            to[x] = std::min(std::min(above[x], at[x]), below[x]);
    }
    for (int32_t tile = 0; tile < kTilesAcross * kTilesDown; ++tile)
    {
        const float* const first =
            m_nearness.data() + size_t(tile / kTilesAcross) * kTile * kWidth + size_t(tile % kTilesAcross) * kTile;
        float least = first[0];
        float most = first[0];
        for (int32_t y = 0; y < kTile; ++y)
        {
            for (int32_t x = 0; x < kTile; ++x)
            {
                least = std::min(least, first[y * kWidth + x]);
                most = std::max(most, first[y * kWidth + x]);
            }
        }
        m_least[tile] = least;
        m_most[tile] = most;
    }
}

bool DepthSketch::Hides(const std::array<ClipPoint, 8>& corners) const
{
    if (m_isEmpty)
        return false;
    float left = 1.0f, right = -1.0f, top = 1.0f, bottom = -1.0f;
    float nearest = INFINITY;
    for (const ClipPoint& corner : corners)
    {
        if (!(corner.w >= kNearest))
            return false;
        const float perW = 1.0f / corner.w;
        left = std::min(left, corner.x * perW);
        right = std::max(right, corner.x * perW);
        top = std::min(top, -corner.y * perW);
        bottom = std::max(bottom, -corner.y * perW);
        nearest = std::min(nearest, corner.w);
    }
    if (!(left < 1.0f && right > -1.0f && top < 1.0f && bottom > -1.0f))
        return false;
    const auto pixel = [](float at, int32_t size)
    {
        const float place = (std::clamp(at, -1.0f, 1.0f) * 0.5f + 0.5f) * static_cast<float>(size);
        return std::min(static_cast<int32_t>(place), size - 1);
    };
    const int32_t x0 = pixel(left, kWidth);
    const int32_t x1 = pixel(right, kWidth);
    const int32_t y0 = pixel(top, kHeight);
    const int32_t y1 = pixel(bottom, kHeight);
    const float nearness = kMargin / nearest;
    for (int32_t ty = y0 / kTile; ty <= y1 / kTile; ++ty)
    {
        for (int32_t tx = x0 / kTile; tx <= x1 / kTile; ++tx)
        {
            const int32_t tile = ty * kTilesAcross + tx;
            if (m_least[tile] > nearness)
                continue;
            if (m_most[tile] <= nearness)
                return false;
            for (int32_t y = std::max(y0, ty * kTile); y <= std::min(y1, ty * kTile + kTile - 1); ++y)
            {
                for (int32_t x = std::max(x0, tx * kTile); x <= std::min(x1, tx * kTile + kTile - 1); ++x)
                {
                    if (m_nearness[size_t(y) * kWidth + x] <= nearness)
                        return false;
                }
            }
        }
    }
    return true;
}

OccluderDraws* Occlusion::BeginSlice(int32_t slice)
{
    m_draws[slice].clear();
    return &m_draws[slice];
}

// Those that take up the most of the screen for their triangles first, until there are enough.
void Occlusion::DrawLevel(const Vec4& eye)
{
    std::vector<std::pair<float, const OccluderDraw*>> order;
    for (const OccluderDraws& draws : m_draws)
    {
        for (const OccluderDraw& draw : draws)
        {
            const Place& low = draw.mesh->low;
            const Place& high = draw.mesh->high;
            const Matrix44 toWorld = draw.toWorld;
            const auto length = [](const Vec4& row) { return std::hypot(row.x, row.y, row.z); };
            const float radius = std::hypot(high[0] - low[0], high[1] - low[1], high[2] - low[2]) * 0.5f *
                                 std::max({length(toWorld.r[0]), length(toWorld.r[1]), length(toWorld.r[2])});
            const float middle[3] = {(low[0] + high[0]) * 0.5f, (low[1] + high[1]) * 0.5f, (low[2] + high[2]) * 0.5f};
            Vec4 away{toWorld.r[3].x - eye.x, toWorld.r[3].y - eye.y, toWorld.r[3].z - eye.z, 0.0f};
            for (int i = 0; i < 3; ++i)
            {
                away.x += middle[i] * toWorld.r[i].x;
                away.y += middle[i] * toWorld.r[i].y;
                away.z += middle[i] * toWorld.r[i].z;
            }
            const float size = radius / std::max(length(away), radius);
            if (radius > kLeastRadius && size > kLeastSize && !draw.mesh->triangles.empty())
                order.emplace_back(size * size / static_cast<float>(draw.mesh->triangles.size()), &draw);
        }
    }
    std::sort(order.begin(), order.end(), [](const auto& a, const auto& b) { return a.first > b.first; });
    DepthSketch& sketch = m_sketches[m_turn];
    size_t triangles = 0;
    for (const auto& [size, draw] : order)
    {
        triangles += draw->mesh->triangles.size();
        if (triangles > kMostTriangles)
            break;
        sketch.Draw(*draw);
    }
    sketch.Finish();
}

void Occlusion::BeginFrame(const RendererFrameBuffer* buffer, int32_t viewport, const ModelInstance* level)
{
    if (std::exchange(m_level, level) != level)
    {
        for (OccluderDraws& draws : m_draws)
            draws.clear();
    }
    m_turn ^= 1;
    const RendererViewFrame& frame = buffer->views[viewport];
    m_sketches[m_turn].Begin(Matrix44_Multiply(frame.view, frame.projection));
    if (g_testsOcclusion)
        DrawLevel(frame.eye);
}

OcclusionView::OcclusionView(const Occlusion& occlusion, const Matrix44& whole, const Matrix44& projection)
    : m_occlusion(occlusion), m_scale(projection.r[1].y / whole.r[1].y),
      m_offset((projection.r[2].y - whole.r[2].y * m_scale) / whole.r[2].w)
{
}

// The pictures between two frames blend the places on the screen that it has in both.
bool OcclusionView::Hides(const ModelMesh& mesh, const Matrix44& toScreen, const float (*motion)[4]) const
{
    const DepthSketch& now = m_occlusion.m_sketches[m_occlusion.m_turn];
    const DepthSketch& then = m_occlusion.m_sketches[m_occlusion.m_turn ^ 1];
    if (now.IsEmpty() || (motion && then.IsEmpty()))
        return false;
    std::array<ClipPoint, 8> corners;
    std::array<float, 8> depths;
    for (uint32_t i = 0; i < corners.size(); ++i)
    {
        const Place corner{i & 1 ? mesh.high[0] : mesh.low[0], i & 2 ? mesh.high[1] : mesh.low[1],
                           i & 4 ? mesh.high[2] : mesh.low[2]};
        corners[i] = ToClip(corner, toScreen);
        depths[i] = corner[0] * toScreen.r[0].z + corner[1] * toScreen.r[1].z + corner[2] * toScreen.r[2].z +
                    toScreen.r[3].z;
    }
    std::array<ClipPoint, 8> whole = corners;
    for (ClipPoint& corner : whole)
        corner.y = WholeY(corner.y, corner.w);
    if (!now.Hides(whole))
        return false;
    if (!motion)
        return true;
    for (uint32_t i = 0; i < corners.size(); ++i)
    {
        const ClipPoint at = corners[i];
        const auto change = [&](uint32_t column)
        {
            return at.x * motion[0][column] + at.y * motion[1][column] + depths[i] * motion[2][column] +
                   at.w * motion[3][column];
        };
        const float w = at.w + change(3);
        whole[i] = {at.x + change(0), WholeY(at.y + change(1), w), w};
    }
    return then.Hides(whole);
}
