#include <algorithm>
#include <cstdlib>
#include <cstring>
#include <memory>
#include <mutex>
#include <vector>

#include "core/jobs.h"
#include "game/path_mesh.h"
#include "libraries/path_engine.h"
#include "pathengine/document.h"
#include "pathengine/path_engine.h"

using namespace pathengine;

namespace
{
constexpr int32_t kDefaultTries = 50;
constexpr int32_t kShapeRange = 8191;
constexpr int32_t kCollisionVersion = 2;
constexpr int32_t kPathfindVersion = 4;
constexpr PathEnginePosition kNowhere{0, 0, -1};

std::unique_ptr<PathEngineRootInterface> g_root;

int32_t RandomBelow(int32_t limit)
{
    return static_cast<int32_t>(g_root->Random()) % limit;
}

// Whether the mesh's own costs or the context's close the surface there.
bool Impassable(const PathEngineMesh* mesh, const PathEngineContext* context, const Place& place)
{
    const int32_t surface = mesh->data->SurfaceAt(place);
    if (surface < 0)
        return true;
    const auto closed = [index = static_cast<size_t>(surface)](const std::vector<float>& costs) {
        return index < costs.size() && costs[index] == kImpassable;
    };
    return closed(mesh->data->baseCosts) || (context && closed(context->costs));
}

bool OnMesh(const PathEngineMesh* mesh, const PathEnginePosition& position)
{
    return position.cell >= 0 && position.cell < mesh->data->cells.Count();
}

std::vector<Point> Square(Point centre, int32_t distance)
{
    return {{centre.x - distance, centre.y - distance},
            {centre.x - distance, centre.y + distance},
            {centre.x + distance, centre.y + distance},
            {centre.x + distance, centre.y - distance}};
}

bool IsPreprocess(const uint8_t* data, int32_t size, const char* name, int32_t version)
{
    DocumentReader reader(data, size, false);
    return reader.Open() && reader.Name() == name && reader.Integer("majorVersion") == version;
}

void* MakePath(std::vector<PathPoint> points)
{
    return points.empty() ? nullptr : new PathEnginePath(Path(std::move(points)));
}

void* FindPath(PathEngineAgent* agent, PathEngineContext* context, const int32_t* target, PathQueryCallback* callback)
{
    const Place start = ToPlace(agent->Position());
    const Query query = MakeQuery(agent->mesh, agent->shape, context, nullptr, true);
    return MakePath(query.FindPath(start, {{target[0], target[1]}, target[2]}, callback));
}

void* FindPathAway(PathEngineAgent* agent, PathEngineContext* context, const int32_t* awayFrom, int32_t distance,
                   PathQueryCallback* callback)
{
    const Place start = ToPlace(agent->Position());
    const Query query = MakeQuery(agent->mesh, agent->shape, context, nullptr, true);
    return MakePath(query.FindPathAway(start, {{awayFrom[0], awayFrom[1]}, awayFrom[2]}, distance, callback));
}
} // namespace

// 0x82BC7F80
PathEngineRootInterface* PathEngine_InitialiseAndObtainRootInterface(void* errorHandler)
{
    const std::lock_guard guard(Lock());
    if (g_root)
    {
        g_root->Error("NonFatal", "PathEngine is already initialised.");
        return g_root.get();
    }
    g_root = std::make_unique<PathEngineRootInterface>(static_cast<PathErrorHandler*>(errorHandler));
    return g_root.get();
}

// 0x82BC8000
void PathEngine_Shutdown()
{
    const std::lock_guard guard(Lock());
    g_root.reset();
}

// 0x821E3080. A convex clockwise outline around the origin, or null.
PathEngineShape* PathEngineRootInterface_NewShape(PathEngineRootInterface* root, int32_t count, const int32_t* coords)
{
    if (count < 3)
    {
        root->Error("NonFatal", "A shape needs three vertices.");
        return nullptr;
    }
    std::vector<Point> points;
    for (int32_t i = 0; i < count; ++i)
    {
        const Point p{coords[i * 2], coords[i * 2 + 1]};
        if (std::abs(p.x) > kShapeRange || std::abs(p.y) > kShapeRange)
        {
            root->Error("NonFatal", "A shape's vertex is out of range.");
            return nullptr;
        }
        points.push_back(p);
    }
    for (int32_t i = 0; i < count; ++i)
    {
        if (Side(points[i], points[(i + 1) % count], points[(i + 2) % count]) > 0)
        {
            root->Error("NonFatal", "A shape isn't convex and clockwise.");
            return nullptr;
        }
    }
    if (Hull(points).size() < 3 || !Inside(points.data(), count, Point{}))
    {
        root->Error("NonFatal", "A shape doesn't contain its origin.");
        return nullptr;
    }
    return new PathEngineShape(std::move(points));
}

// 0x82BCB0C0
PathEngineMesh* PathEngineRootInterface_LoadMesh(PathEngineRootInterface* root, const char* format, const uint8_t* data,
                                               int32_t size, const char* const*)
{
    auto mesh = std::make_shared<MeshData>();
    if (!format || !mesh->Load(data, size, std::strcmp(format, "xml") == 0))
    {
        root->Error("NonFatal", "The mesh couldn't be read.");
        return nullptr;
    }
    return new PathEngineMesh(std::move(mesh));
}

// 0x82BC83B8
void PathEngineRootInterface_SeedRandom(PathEngineRootInterface* root, uint32_t seed)
{
    root->Seed(seed);
}

// 0x82BCAAB0
bool PathEngineRootInterface_IsCollisionDataValid(PathEngineRootInterface*, const uint8_t* data, int32_t size)
{
    return IsPreprocess(data, size, "collisionPreprocess", kCollisionVersion);
}

// 0x82BCAB58
bool PathEngineRootInterface_IsPathDataValid(PathEngineRootInterface*, const uint8_t* data, int32_t size)
{
    return IsPreprocess(data, size, "pathfindPreprocess", kPathfindVersion);
}

// 0x82BD2F20
void PathEngineMesh_Destroy(PathEngineMesh* mesh)
{
    mesh->Destroy();
}

// 0x82205008. On the highest ground at or below the point's z.
PathEnginePosition PathEngineMesh_GetPositionBelow(PathEngineMesh* mesh, const int32_t* point)
{
    return ToPosition(mesh->data->PlaceBelow({point[0], point[1]}, point[2]));
}

// 0x821B5668
PathEnginePosition PathEngineMesh_GetPositionNear(PathEngineMesh* mesh, const int32_t* point, int32_t horizontal, int32_t vertical)
{
    return ToPosition(mesh->data->PlaceNear({point[0], point[1]}, point[2], horizontal, vertical));
}

// 0x82BDC700. A random crossable position in the square around this one that's joined to it.
PathEnginePosition PathEngineMesh_GetRandomPositionInSquare(PathEngineMesh* mesh, PathEngineContext* context, const PathEnginePosition* position,
                                      int32_t distance, int32_t maxTries)
{
    if (!OnMesh(mesh, *position))
        return kNowhere;
    const std::lock_guard guard(Lock());
    const Place centre = ToPlace(*position);
    const std::vector<Point> square = Square(centre.point, distance);
    const Tiles& tiles = mesh->data->cells;
    const std::vector<int32_t> cells = tiles.Flood(square, centre.cell);
    for (int32_t tries = maxTries ? maxTries : kDefaultTries; tries > 0; --tries)
    {
        const int32_t cell = cells[RandomBelow(static_cast<int32_t>(cells.size()))];
        const Box box = BoxOf(tiles.Points(cell), tiles.EdgeCount(cell));
        const Point from{std::max(box.min.x, square[0].x), std::max(box.min.y, square[0].y)};
        const Point to{std::min(box.max.x, square[2].x), std::min(box.max.y, square[2].y)};
        const uint32_t across = g_root->Random();
        const uint32_t up = g_root->Random();
        const Point size = to - from;
        if (size.x <= 0 || size.y <= 0)
            continue;
        const Point offset{static_cast<int32_t>(across) % size.x, static_cast<int32_t>(up) % size.y};
        const Place place{from + offset, cell};
        if (tiles.Contains(cell, place.point) && !Impassable(mesh, context, place))
            return ToPosition(place);
    }
    return kNowhere;
}

// 0x82BDC950. Likewise in the parallelogram of the four corners, which are given from the centre.
PathEnginePosition PathEngineMesh_GetRandomPositionInQuad(PathEngineMesh* mesh, PathEngineContext* context, const PathEnginePosition* centre,
                                      const int32_t* corners, int32_t maxTries)
{
    if (!OnMesh(mesh, *centre))
        return kNowhere;
    const std::lock_guard guard(Lock());
    const Place middle = ToPlace(*centre);
    std::vector<Point> points;
    for (int32_t i = 0; i < 4; ++i)
        points.push_back(middle.point + Point{corners[i * 2], corners[i * 2 + 1]});
    const std::vector<Point> outline = Hull(points);
    if (outline.size() < 3)
        return kNowhere;
    const Point u = points[0] - points[3];
    const Point v = points[2] - points[3];
    const Tiles& tiles = mesh->data->cells;
    const std::vector<int32_t> cells = tiles.Flood(outline, middle.cell);
    const auto part = [](int32_t random, int32_t extent) {
        if (!extent)
            return 0;
        const int32_t length = random % std::abs(extent);
        return extent < 0 ? -length : length;
    };
    for (int32_t tries = maxTries ? maxTries : kDefaultTries; tries > 0; --tries)
    {
        const auto alongU = static_cast<int32_t>(g_root->Random());
        const auto alongV = static_cast<int32_t>(g_root->Random());
        const Point p = points[3] + Point{part(alongU, u.x) + part(alongV, v.x), part(alongU, u.y) + part(alongV, v.y)};
        if (!Inside(outline.data(), static_cast<int32_t>(outline.size()), p))
            continue;
        const auto cell = std::find_if(cells.begin(), cells.end(), [&](int32_t c) { return tiles.Contains(c, p); });
        if (cell != cells.end() && !Impassable(mesh, context, {p, *cell}))
            return ToPosition({p, *cell});
    }
    return kNowhere;
}

// 0x82BDCC40
float PathEngineMesh_GetHeightAt(PathEngineMesh* mesh, const PathEnginePosition* position)
{
    return mesh->data->HeightAt(ToPlace(*position));
}

// 0x82BD96B0. Makes the context's agents obstacles of the mesh itself, and its costs the mesh's.
void PathEngineMesh_BurnInContext(PathEngineMesh* mesh, PathEngineContext* context)
{
    if (!context)
        return;
    const std::lock_guard guard(Lock());
    if (!context->sets.empty() && g_root)
        g_root->Error("NonFatal", "Obstacle sets in a context aren't burnt into the mesh.");
    for (const PathEngineAgent* const agent : context->agents)
    {
        if (OnMesh(mesh, agent->Position()))
            mesh->data->obstacles.push_back({ToPlace(agent->Position()), agent->shape->outline->points});
    }
    mesh->data->AddCosts(context->costs);
    mesh->ClearShapes();
}

// 0x82BD6F08
int32_t PathEngineMesh_AddEndPoint(PathEngineMesh* mesh, const PathEnginePosition* position)
{
    const std::lock_guard guard(Lock());
    mesh->endPoints.push_back(*position);
    return static_cast<int32_t>(mesh->endPoints.size()) - 1;
}

// 0x82BD1E40
int32_t PathEngineMesh_AddConnection(PathEngineMesh* mesh, int32_t from, int32_t to, int32_t penalty)
{
    const std::lock_guard guard(Lock());
    mesh->connections.push_back({from, to, penalty});
    return static_cast<int32_t>(mesh->connections.size()) - 1;
}

// 0x82BD30C0
int32_t PathEngineMesh_GetEndPointCount(PathEngineMesh* mesh)
{
    const std::lock_guard guard(Lock());
    return static_cast<int32_t>(mesh->endPoints.size());
}

// 0x82BD4428
PathEnginePosition PathEngineMesh_GetEndPoint(PathEngineMesh* mesh, int32_t index)
{
    const std::lock_guard guard(Lock());
    return mesh->endPoints[index];
}

// 0x82BD3110
int32_t PathEngineMesh_GetConnectionCount(PathEngineMesh* mesh)
{
    const std::lock_guard guard(Lock());
    return static_cast<int32_t>(mesh->connections.size());
}

// 0x82BD3160
void PathEngineMesh_GetConnection(PathEngineMesh* mesh, int32_t index, int32_t* from, int32_t* to, int32_t* penalty)
{
    const std::lock_guard guard(Lock());
    const Connection& connection = mesh->connections[index];
    *from = connection.from;
    *to = connection.to;
    *penalty = connection.penalty;
}

// 0x82BD6F60. The attributes are options, which the game doesn't use.
void PathEngineMesh_BuildCollision(PathEngineMesh* mesh, PathEngineShape* shape, int32_t)
{
    const std::lock_guard guard(Lock());
    mesh->Shape(*shape->outline);
}

// 0x82BD7058
void PathEngineMesh_BuildPathGraph(PathEngineMesh* mesh, PathEngineShape* shape, int32_t)
{
    const std::lock_guard guard(Lock());
    mesh->Shape(*shape->outline, true);
}

// 0x82BD1E98. The Xbox lets go of what it only needs for making preprocesses; nothing is kept for that here.
void PathEngineMesh_ReleaseBuildData(PathEngineMesh*)
{
}

// 0x82BD73D0
uint8_t PathEngineMesh_HasCollisionFor(PathEngineMesh* mesh, PathEngineShape* shape)
{
    const std::lock_guard guard(Lock());
    return shape && mesh->FindShape(*shape->outline) ? 1 : 0;
}

// 0x82BD7448
uint8_t PathEngineMesh_HasPathGraphFor(PathEngineMesh* mesh, PathEngineShape* shape)
{
    const std::lock_guard guard(Lock());
    const std::shared_ptr<ShapeData> data = shape ? mesh->FindShape(*shape->outline) : nullptr;
    return data && data->HasGraph() ? 1 : 0;
}

// 0x82BDF330. Expanding the obstacles takes milliseconds, so the block isn't needed.
void PathEngineMesh_LoadCollision(PathEngineMesh* mesh, PathEngineShape* shape, const uint8_t*, int32_t)
{
    if (!shape)
        return;
    const std::lock_guard guard(Lock());
    mesh->Shape(*shape->outline);
}

// 0x82BDE980. A block that isn't this mesh's or shape's is made anew.
void PathEngineMesh_LoadPathGraph(PathEngineMesh* mesh, PathEngineShape* shape, const uint8_t* data, int32_t size)
{
    if (!shape)
        return;
    const std::lock_guard guard(Lock());
    const std::shared_ptr<ShapeData> made = mesh->Shape(*shape->outline);
    if (!made->LoadGraph(data, size))
        made->BuildGraph();
}

// 0x82243FA8
PathEngineAgent* PathEngineMesh_NewAgent(PathEngineMesh* mesh, PathEngineShape* shape, const PathEnginePosition* position)
{
    return shape ? new PathEngineAgent(mesh, shape, *position) : nullptr;
}

// 0x82BD74C0
PathEngineContext* PathEngineMesh_NewContext(PathEngineMesh* mesh)
{
    return new PathEngineContext(mesh);
}

// 0x82BD1F10
PathEngineObstacleSet* PathEngineMesh_NewObstacleSet(PathEngineMesh*)
{
    return new PathEngineObstacleSet;
}

// 0x82BD7530. The nearest place the shape fits at, in the square of that half size.
PathEnginePosition PathEngineMesh_FindClosestFreePosition(PathEngineMesh* mesh, PathEngineShape* shape, PathEngineContext* context,
                                      const PathEnginePosition* position, int32_t maxDistance)
{
    if (!shape)
        return kNowhere;
    return ToPosition(MakeQuery(mesh, shape, context, nullptr, false).ClosestFree(ToPlace(*position), maxDistance));
}

// 0x82205448. Whether the surface there can't be crossed.
uint8_t PathEngineMesh_IsImpassableAt(PathEngineMesh* mesh, PathEngineContext* context, const PathEnginePosition* position)
{
    const std::lock_guard guard(Lock());
    return Impassable(mesh, context, ToPlace(*position)) ? 1 : 0;
}

// 0x821D6A98
void PathEngineShape_Destroy(PathEngineShape* shape)
{
    shape->Destroy();
}

void PathEngineObject_Destroy(void* object)
{
    static_cast<PathEngineObject*>(object)->Destroy();
}

// 0x82BE51D0
void PathEngineContext_Destroy(PathEngineContext* context)
{
    context->Destroy();
}

// 0x82BE4098
void PathEngineContext_AddAgent(PathEngineContext* context, PathEngineAgent* agent)
{
    const std::lock_guard guard(Lock());
    if (!agent || std::find(context->agents.begin(), context->agents.end(), agent) != context->agents.end())
        return;
    context->agents.push_back(agent);
    agent->contexts.push_back(context);
}

// 0x82BE40E8
void PathEngineContext_RemoveAgent(PathEngineContext* context, PathEngineAgent* agent)
{
    const std::lock_guard guard(Lock());
    if (!agent)
        return;
    std::erase(context->agents, agent);
    std::erase(agent->contexts, context);
}

// 0x82BE4138
int32_t PathEngineContext_GetAgentCount(PathEngineContext* context)
{
    const std::lock_guard guard(Lock());
    return static_cast<int32_t>(context->agents.size());
}

// 0x82BE41A0
PathEngineAgent* PathEngineContext_GetAgent(PathEngineContext* context, int32_t index)
{
    const std::lock_guard guard(Lock());
    return context->agents[index];
}

// 0x82BE4B90
void PathEngineContext_AddObstacleSet(PathEngineContext* context, PathEngineObstacleSet* set)
{
    const std::lock_guard guard(Lock());
    if (!set || std::find(context->sets.begin(), context->sets.end(), set) != context->sets.end())
        return;
    context->sets.push_back(set);
    set->contexts.push_back(context);
}

// 0x82BE4C48
void PathEngineContext_RemoveObstacleSet(PathEngineContext* context, PathEngineObstacleSet* set)
{
    const std::lock_guard guard(Lock());
    if (!set)
        return;
    std::erase(context->sets, set);
    std::erase(set->contexts, context);
}

// 0x82BE4CB0
int32_t PathEngineContext_GetObstacleSetCount(PathEngineContext* context)
{
    const std::lock_guard guard(Lock());
    return static_cast<int32_t>(context->sets.size());
}

// 0x82BE4D08
PathEngineObstacleSet* PathEngineContext_GetObstacleSet(PathEngineContext* context, int32_t index)
{
    const std::lock_guard guard(Lock());
    return context->sets[index];
}

// 0x82BE5228. Makes what the shape's queries need of the context's costs ahead of them.
void PathEngineContext_PrepareCostsForShape(PathEngineContext* context, PathEngineShape* shape)
{
    if (!shape)
        return;
    const std::lock_guard guard(Lock());
    context->OverlayFor(context->mesh->Shape(*shape->outline, true));
}

// 0x82BE4660
void PathEngineContext_SetSurfaceCost(PathEngineContext* context, int32_t index, float cost)
{
    const std::lock_guard guard(Lock());
    if (index < 0)
        return;
    if (static_cast<size_t>(index) >= context->costs.size())
        context->costs.resize(static_cast<size_t>(index) + 1, 0.0f);
    context->costs[index] = cost;
    context->overlays.clear();
}

// 0x82BE4720. The least x and y, then the greatest.
void PathEngineContext_SetBounds(PathEngineContext* context, const int32_t* bounds)
{
    const std::lock_guard guard(Lock());
    std::copy_n(bounds, 4, context->bounds);
    context->bounded = true;
}

// 0x82BE4790
void PathEngineContext_ClearBounds(PathEngineContext* context)
{
    const std::lock_guard guard(Lock());
    context->bounded = false;
}

// 0x82BE47E8. A connection's penalty in this context, -1 to close it.
void PathEngineContext_SetConnectionPenalty(PathEngineContext* context, int32_t value, int32_t penalty)
{
    const std::lock_guard guard(Lock());
    const std::vector<Connection>& connections = context->mesh->connections;
    std::vector<int64_t>& costs = context->connectionCosts;
    if (value < 0 || static_cast<size_t>(value) >= connections.size())
        return;
    for (size_t i = costs.size(); i < connections.size(); ++i)
        costs.push_back(context->mesh->ConnectionCost(connections[i], connections[i].penalty));
    costs[value] = penalty == -1 ? -1 : context->mesh->ConnectionCost(connections[value], penalty);
}

// 0x82BE6A28
void PathEngineObstacleSet_Destroy(PathEngineObstacleSet* set)
{
    set->Destroy();
}

// 0x821DE798
void PathEngineObstacleSet_AddAgent(PathEngineObstacleSet* set, PathEngineAgent* agent)
{
    const std::lock_guard guard(Lock());
    if (!agent || std::find(set->agents.begin(), set->agents.end(), agent) != set->agents.end())
        return;
    set->agents.push_back(agent);
    agent->sets.push_back(set);
}

// 0x821DF000
void PathEngineObstacleSet_RemoveAgent(PathEngineObstacleSet* set, PathEngineAgent* agent)
{
    const std::lock_guard guard(Lock());
    if (!agent)
        return;
    std::erase(set->agents, agent);
    std::erase(agent->sets, set);
}

// 0x8220D8A0
bool PathEngineObstacleSet_HasAgent(PathEngineObstacleSet* set, PathEngineAgent* agent)
{
    const std::lock_guard guard(Lock());
    return std::find(set->agents.begin(), set->agents.end(), agent) != set->agents.end();
}

// 0x821D6A30
void PathEngineAgent_Destroy(PathEngineAgent* agent)
{
    agent->Destroy();
}

// 0x829F49F8
void* PathEngineAgent_GetShape(PathEngineAgent* agent)
{
    return agent->shape;
}

// 0x821D6CB8
void PathEngineAgent_SetUserData(PathEngineAgent* agent, void* userData)
{
    agent->userData = userData;
}

// 0x8224A3B0
PathEnginePosition PathEngineAgent_GetPosition(PathEngineAgent* agent)
{
    return agent->Position();
}

// 0x82205570
void PathEngineAgent_MoveTo(PathEngineAgent* agent, const PathEnginePosition* position)
{
    agent->Move(*position);
}

// 0x82BE5488. Whether something else is in its way at the position.
uint8_t PathEngineAgent_IsBlockedAt(PathEngineAgent* agent, PathEngineContext* context, const PathEnginePosition* position)
{
    if (!OnMesh(agent->mesh, *position))
        return 1;
    return MakeQuery(agent->mesh, agent->shape, context, agent, false).Blocked(ToPlace(*position)) ? 1 : 0;
}

// 0x82BE5708
void* PathEngineAgent_FindPath(PathEngineAgent* agent, PathEngineContext* context, const int32_t* target)
{
    return FindPath(agent, context, target, nullptr);
}

// 0x82BE5780
void* PathEngineAgent_FindPathWithAbort(PathEngineAgent* agent, PathEngineContext* context, const int32_t* target,
                            PathQueryCallback* callback)
{
    return FindPath(agent, context, target, callback);
}

// 0x82BE5800
void* PathEngineAgent_FindPathAway(PathEngineAgent* agent, PathEngineContext* context, const int32_t* awayFrom, int32_t distance)
{
    return FindPathAway(agent, context, awayFrom, distance, nullptr);
}

// 0x82BE5880
void* PathEngineAgent_FindPathAwayWithAbort(PathEngineAgent* agent, PathEngineContext* context, const int32_t* awayFrom, int32_t distance,
                            PathQueryCallback* callback)
{
    return FindPathAway(agent, context, awayFrom, distance, callback);
}

// 0x82BE52F0. Gives something other than null when it ran into something; the game doesn't look into it.
void* PathEngineAgent_AdvanceAlongPath(PathEngineAgent* agent, void* path, float distance, PathEngineContext* context)
{
    if (!path)
        return nullptr;
    Path& followed = static_cast<PathEnginePath*>(path)->path;
    const bool hit = followed.Advance(MakeQuery(agent->mesh, agent->shape, context, nullptr, false), distance);
    agent->Move(ToPosition(followed.At(0).place));
    return hit ? agent : nullptr;
}

// 0x82BE5A10. The heading at the start, a section's length, and the turn ratio to try first and the one after it.
void* PathEngineAgent_NewCurvedPath(PathEngineAgent* agent, void* path, PathEngineContext* context, int32_t headingX, int32_t headingY,
                            int32_t sections, float firstTurnRatio, float secondTurnRatio)
{
    if (!path)
        return nullptr;
    const Query query = MakeQuery(agent->mesh, agent->shape, context, nullptr, false);
    return new PathEnginePath(static_cast<PathEnginePath*>(path)->path.Curved(query, {headingX, headingY}, sections, firstTurnRatio, secondTurnRatio));
}

// 0x82BCC700
void PathEnginePath_Destroy(void* path)
{
    static_cast<PathEnginePath*>(path)->Destroy();
}

// 0x82200A50
int32_t PathEnginePath_GetPointCount(void* path)
{
    return static_cast<PathEnginePath*>(path)->path.Count();
}

// 0x821E7C30
PathEnginePosition PathEnginePath_GetPoint(void* path, int32_t index)
{
    return ToPosition(static_cast<PathEnginePath*>(path)->path.At(index).place);
}

// 0x82BCB998
int32_t PathEnginePath_GetConnectionFrom(void* path, int32_t index)
{
    return static_cast<PathEnginePath*>(path)->path.At(index).connection;
}
