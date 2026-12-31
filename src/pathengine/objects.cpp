#include <algorithm>
#include <unordered_set>
#include <utility>

#include "game/path_mesh.h"
#include "pathengine/path_engine.h"

using namespace pathengine;

namespace
{
constexpr size_t kMostShapes = 16;   // of a mesh, before the ones without a graph go again
constexpr size_t kMostExpansions = 8; // an agent keeps

std::unordered_set<PathEngineObject*>& Objects()
{
    static std::unordered_set<PathEngineObject*> objects;
    return objects;
}

template <class T>
void Remove(std::vector<T*>& list, const T* item)
{
    list.erase(std::remove(list.begin(), list.end(), item), list.end());
}
} // namespace

namespace pathengine
{
std::recursive_mutex& Lock()
{
    static std::recursive_mutex lock;
    return lock;
}

Place ToPlace(const PathEnginePosition& position)
{
    return {{position.x, position.y}, position.cell};
}

PathEnginePosition ToPosition(const Place& place)
{
    return {place.point.x, place.point.y, place.cell};
}

Query MakeQuery(PathEngineMesh* mesh, const PathEngineShape* shape, PathEngineContext* context,
                const PathEngineAgent* except, bool paths)
{
    const std::lock_guard guard(Lock());
    Query query;
    const std::shared_ptr<ShapeData> data = mesh->Shape(*shape->outline, paths);
    query.shape = data;
    if (paths)
    {
        for (size_t i = 0; i < mesh->connections.size(); ++i)
        {
            const Connection& connection = mesh->connections[i];
            const int64_t cost = context && i < context->connectionCosts.size()
                                     ? context->connectionCosts[i]
                                     : mesh->ConnectionCost(connection, connection.penalty);
            if (cost >= 0)
            {
                query.connections.push_back({static_cast<int32_t>(i), ToPlace(mesh->endPoints[connection.from]),
                                             ToPlace(mesh->endPoints[connection.to]), cost});
            }
        }
    }
    if (!context)
        return query;
    if (paths)
    {
        std::shared_ptr<Overlay> overlay = context->OverlayFor(data);
        if (overlay->changed)
            query.overlay = std::move(overlay);
        query.bounded = context->bounded;
        query.bounds = {{context->bounds[0], context->bounds[1]}, {context->bounds[2], context->bounds[3]}};
    }
    const auto add = [&](const std::vector<PathEngineAgent*>& agents) {
        for (PathEngineAgent* const agent : agents)
        {
            if (agent != except && agent->data == mesh->data)
                query.AddObstacle(agent->ObstacleFor(data->outline));
        }
    };
    add(context->agents);
    for (const PathEngineObstacleSet* const set : context->sets)
        add(set->agents);
    return query;
}
} // namespace pathengine

PathEngineObject::PathEngineObject()
{
    const std::lock_guard guard(Lock());
    Objects().insert(this);
}

PathEngineObject::~PathEngineObject()
{
    const std::lock_guard guard(Lock());
    Objects().erase(this);
}

void PathEngineObject::Destroy()
{
    delete this;
}

PathEngineShape::PathEngineShape(std::vector<Point> points)
    : outline([&points] {
        static uint32_t last = 0;
        const std::lock_guard guard(Lock());
        auto made = std::make_shared<Outline>();
        made->id = ++last;
        made->points = std::move(points);
        return made;
    }())
{
}

void PathEngineShape::Destroy()
{
    const std::lock_guard guard(Lock());
    if (destroyed)
        return;
    destroyed = true;
    Release();
}

void PathEngineShape::AddReference()
{
    ++references;
}

void PathEngineShape::Release()
{
    if (--references == 0)
        delete this;
}

PathEngineMesh::PathEngineMesh(std::shared_ptr<MeshData> meshData)
    : data(std::move(meshData))
{
}

std::shared_ptr<ShapeData> PathEngineMesh::FindShape(const Outline& outline) const
{
    for (const std::shared_ptr<ShapeData>& shape : shapes)
    {
        if (shape->outline.points == outline.points)
            return shape;
    }
    return nullptr;
}

std::shared_ptr<ShapeData> PathEngineMesh::Shape(const Outline& outline, bool graph)
{
    std::shared_ptr<ShapeData> shape = FindShape(outline);
    if (!shape)
    {
        if (shapes.size() >= kMostShapes)
            std::erase_if(shapes, [](const std::shared_ptr<ShapeData>& s) { return !s->HasGraph(); });
        shape = std::make_shared<ShapeData>(data, outline);
        shape->BuildZones();
        shapes.push_back(shape);
    }
    if (graph && !shape->HasGraph())
        shape->BuildGraph();
    return shape;
}

void PathEngineMesh::ClearShapes()
{
    shapes.clear();
}

int64_t PathEngineMesh::ConnectionCost(const Connection& connection, int32_t penalty) const
{
    const Point from = ToPlace(endPoints[connection.from]).point;
    const Point to = ToPlace(endPoints[connection.to]).point;
    return std::max<int64_t>(static_cast<int64_t>(Length(to - from)) + penalty, 0);
}

PathEngineAgent::PathEngineAgent(PathEngineMesh* onMesh, PathEngineShape* withShape, const PathEnginePosition& at)
    : mesh(onMesh)
    , data(onMesh->data)
    , shape(withShape)
    , position(at)
{
    const std::lock_guard guard(Lock());
    shape->AddReference();
}

PathEngineAgent::~PathEngineAgent()
{
    const std::lock_guard guard(Lock());
    for (PathEngineContext* const context : contexts)
        Remove(context->agents, this);
    for (PathEngineObstacleSet* const set : sets)
        Remove(set->agents, this);
    shape->Release();
}

PathEnginePosition PathEngineAgent::Position() const
{
    const std::lock_guard guard(Lock());
    return position;
}

void PathEngineAgent::Move(const PathEnginePosition& to)
{
    const std::lock_guard guard(Lock());
    if (position.x == to.x && position.y == to.y && position.cell == to.cell)
        return;
    position = to;
    obstacles.clear();
}

std::shared_ptr<const Obstacle> PathEngineAgent::ObstacleFor(const Outline& outline)
{
    for (const std::shared_ptr<const Obstacle>& obstacle : obstacles)
    {
        if (obstacle->outline == outline.id)
            return obstacle;
    }
    if (obstacles.size() >= kMostExpansions)
        obstacles.clear();
    obstacles.push_back(MakeObstacle(*data, outline, ToPlace(position), shape->outline->points));
    return obstacles.back();
}

PathEngineObstacleSet::~PathEngineObstacleSet()
{
    const std::lock_guard guard(Lock());
    for (PathEngineAgent* const agent : agents)
        Remove(agent->sets, this);
    for (PathEngineContext* const context : contexts)
        Remove(context->sets, this);
}

PathEngineContext::PathEngineContext(PathEngineMesh* onMesh)
    : mesh(onMesh)
{
}

PathEngineContext::~PathEngineContext()
{
    const std::lock_guard guard(Lock());
    for (PathEngineAgent* const agent : agents)
        Remove(agent->contexts, this);
    for (PathEngineObstacleSet* const set : sets)
        Remove(set->contexts, this);
}

std::shared_ptr<Overlay> PathEngineContext::OverlayFor(const std::shared_ptr<ShapeData>& shape)
{
    for (const std::shared_ptr<Overlay>& overlay : overlays)
    {
        if (overlay->shape == shape)
            return overlay;
    }
    if (overlays.size() >= kMostExpansions)
        overlays.clear();
    overlays.push_back(MakeOverlay(shape, costs));
    return overlays.back();
}

PathEnginePath::PathEnginePath(Path found)
    : path(std::move(found))
{
}

PathEngineRootInterface::PathEngineRootInterface(PathErrorHandler* handler)
    : errorHandler(handler)
{
}

int32_t PathEngineRootInterface::Error(const char* type, const char* description, const char* const* attributes) const
{
    return errorHandler ? errorHandler->HandleError(type, description, attributes) : 0;
}

void PathEngineRootInterface::Seed(uint32_t seed)
{
    const std::lock_guard guard(Lock());
    state = static_cast<int32_t>(seed & 0x7FFFFFFFu);
}

int32_t PathEngineRootInterface::Random15()
{
    state = static_cast<int32_t>(static_cast<uint32_t>(state) * 0x343FDu + 0x269EC3u);
    return (state >> 16) & 0x7FFF;
}

uint32_t PathEngineRootInterface::Random()
{
    const std::lock_guard guard(Lock());
    auto value = static_cast<uint32_t>(Random15()) << 15;
    value = (value ^ static_cast<uint32_t>(Random15())) << 1;
    return value ^ static_cast<uint32_t>(Random15());
}

// 0x82BC99D0. What the game left behind.
void PathEngineRootInterface_DestroyAllObjects(PathEngineRootInterface*)
{
    const std::lock_guard guard(Lock());
    const std::vector<PathEngineObject*> left(Objects().begin(), Objects().end());
    for (PathEngineObject* const object : left)
    {
        if (Objects().contains(object))
            object->Destroy();
    }
}
