#include <algorithm>
#include <cstring>
#include <iterator>
#include <memory>
#include <mutex>
#include <new>
#include <span>
#include <unordered_map>
#include <utility>
#include <variant>
#include <vector>

#include "game/render_passes.h"
#include "render/device.h"
#include "render/draw_queue.h"
#include "render/renderer.h"
#include "render/spin.h"

namespace render
{
namespace
{
constexpr uint32_t kDrawsPerRun = 32; // when they're shared: a thread takes about a tenth of a millisecond over them
constexpr uint32_t kModelsPerDraw = 8; // that take as long as another draw

// By the command buffer's address; the game passes some that aren't really RenderCommandBuffers.
struct CommandLists
{
    std::mutex mutex;
    std::unordered_map<const void*, std::shared_ptr<CommandList>> lists;
};

// What a command buffer leaves open, as the device that runs it has it then.
struct RunContext
{
    TargetStates targets;
    uint32_t tileMask;
    const ConstantChanges* changes[2]; // by stage
};

// Never destroyed: the draw thread can outlast main.
CommandLists& All()
{
    static CommandLists* const lists = new CommandLists;
    return *lists;
}

// A list to record into, with the memory of the command buffer's last one. As on the Xbox that has to have been run,
// and then the game can also change what goes with it.
std::shared_ptr<CommandList> NewList(const void* commands)
{
    std::shared_ptr<CommandList> list;
    {
        CommandLists& all = All();
        const std::lock_guard lock(all.mutex);
        list = std::exchange(all.lists[commands], nullptr);
    }
    if (list)
        WaitForJob(list->lastRun);
    if (!list || list.use_count() != 1)
        return std::make_shared<CommandList>();
    list->arena.Reset();
    list->commands.clear();
    list->runs.clear();
    list->rays.clear();
    return list;
}

std::shared_ptr<CommandList> FindList(const void* commands)
{
    CommandLists& all = All();
    const std::lock_guard lock(all.mutex);
    const auto found = all.lists.find(commands);
    return found == all.lists.end() ? nullptr : found->second;
}

bool HaveSameTargets(const DrawCommand& a, const DrawCommand& b)
{
    const TargetStates& first = a.state.targets;
    const TargetStates& second = b.state.targets;
    if (first.ofRunner || second.ofRunner)
        return first.ofRunner == second.ofRunner;
    return !std::memcmp(first.colors, second.colors, sizeof(first.colors)) &&
           !std::memcmp(&first.depth, &second.depth, sizeof(first.depth));
}

// All that has changed of a stage's constants since a command buffer began.
class ChangesSoFar
{
public:
    void Add(const ConstantChanges* changes)
    {
        if (!changes || changes == m_last)
            return;
        m_last = changes;
        m_packed = nullptr;
        m_changed |= changes->changed;
        ApplyChanges(*changes, m_values);
    }

    const ConstantChanges* Pack(Arena& arena)
    {
        if (!m_packed && m_changed)
            m_packed = PackChanges(arena, m_changed, m_values);
        return m_packed;
    }

private:
    const ConstantChanges* m_last = nullptr;
    const ConstantChanges* m_packed = nullptr;
    uint64_t m_changed = 0;
    float m_values[kFloatRegisters][4]; // only of what changed
};

void DivideIntoRuns(CommandList& list)
{
    ChangesSoFar vertexChanges;
    ChangesSoFar pixelChanges;
    const DrawCommand* before = nullptr;
    uint32_t draws = 0; // in the last run
    for (uint32_t i = 0; i < list.commands.size(); ++i)
    {
        const auto* const found = std::get_if<const DrawCommand*>(&list.commands[i]);
        const DrawCommand* const draw = found ? *found : nullptr;
        const Program* const vertex = draw ? draw->state.vertex.program : nullptr;
        const bool isShared = vertex && !vertex->tessellated && vertex->memory.empty();
        const CommandRun* const last = list.runs.empty() ? nullptr : &list.runs.back();
        if (!last || last->isShared != isShared ||
            (isShared && (draws >= kDrawsPerRun || !HaveSameTargets(*before, *draw))))
        {
            list.runs.push_back({i, 0, isShared, {vertexChanges.Pack(list.arena), pixelChanges.Pack(list.arena)}});
            draws = 0;
        }
        ++list.runs.back().count;
        if (!draw)
            continue;
        draws += 1 + draw->modelCount / kModelsPerDraw;
        vertexChanges.Add(draw->state.vertex.changes);
        pixelChanges.Add(draw->state.pixel.changes);
        before = draw;
    }
}

// Runs some of a command buffer's commands, with what it left open taken from the device that runs it.
class Runner
{
public:
    // constants are the device's, by stage.
    Runner(const RunContext& context, const ConstantBlock* const (&constants)[2], const CommandList& list,
           const CommandRun& run)
        : m_context(context), m_constants(constants), m_tiled(list.tiled), m_run(run),
          m_commands(std::span(list.commands).subspan(run.first, run.count))
    {
    }

    // Gives take the draws, and does the rest itself.
    void Run(const TakeDraw& take)
    {
        for (size_t i = 0; i < m_commands.size(); ++i)
        {
            const CommandList::Command& command = m_commands[i];
            if (i + 1 < m_commands.size())
                Prefetch(m_commands[i + 1]);
            if (const auto* const draw = std::get_if<const DrawCommand*>(&command))
                Run(**draw, take);
            else if (const auto* const clear = std::get_if<const ClearCommand*>(&command))
                Run(**clear);
            else
                Run(*std::get<const ResolveCommand*>(command));
        }
    }

private:
    struct Completed
    {
        ConstantBlock block;
        const ConstantChanges* last; // of those in it
    };

    // Another thread recorded it, so it's rarely in this one's cache. What the draw has beside it was allocated after it.
    static void Prefetch(const CommandList::Command& command)
    {
        constexpr size_t kBytes = 1536;
        constexpr size_t kLine = 64; // not every standard library has a name for it
        const auto* const draw = std::get_if<const DrawCommand*>(&command);
        const auto* const from = draw ? reinterpret_cast<const char*>(*draw) : nullptr;
        for (size_t at = 0; from && at < kBytes; at += kLine)
            PrefetchLine(from + at);
    }

    void Run(const DrawCommand& command, const TakeDraw& take)
    {
        const DrawState& state = command.state;
        // Recording can't set the first tile mask, so it's the one that the whole command buffer is run with.
        take(command, {{Complete(kVertexConstants, state.vertex.changes), Complete(kPixelConstants, state.pixel.changes)},
                       state.targets.ofRunner ? &m_context.targets : &state.targets,
                       m_context.tileMask,
                       !m_tiled});
    }

    void Run(const ClearCommand& command) const
    {
        ClearCommand clear = command;
        SetTargets(clear.targets);
        Clear(clear);
    }

    void Run(const ResolveCommand& command) const
    {
        ResolveCommand resolve = command;
        SetTargets(resolve.targets);
        Resolve(resolve);
    }

    // Every draw comes through here in the order it was recorded in, so nothing that changed is missed.
    const ConstantBlock* Complete(uint32_t stage, const ConstantChanges* changes)
    {
        if (!changes)
            return nullptr;
        std::unique_ptr<Completed>& completed = m_completed[stage];
        if (completed && completed->last == changes)
            return &completed->block;
        if (!completed)
        {
            completed.reset(new Completed{*m_constants[stage], nullptr});
            if (m_run.before[stage])
                ApplyChanges(*m_run.before[stage], completed->block.values);
        }
        completed->last = changes;
        ApplyChanges(*changes, completed->block.values);
        completed->block.version = NextConstantVersion();
        return &completed->block;
    }

    void SetTargets(TargetStates& targets) const
    {
        if (targets.ofRunner)
            targets = m_context.targets;
    }

    const RunContext& m_context;
    const ConstantBlock* const (&m_constants)[2];
    const bool m_tiled;
    const CommandRun& m_run;
    const std::span<const CommandList::Command> m_commands;
    std::unique_ptr<Completed> m_completed[2];
};

void RunList(const CommandList& list, const RunContext& context)
{
    const ConstantBlock* const constants[2] = {LiveConstants(kVertexConstants, context.changes[kVertexConstants]),
                                               LiveConstants(kPixelConstants, context.changes[kPixelConstants])};
    NoteRays(list.rays);
    const std::vector<CommandRun>& runs = list.runs;
    const auto firstDraw = [&](size_t run) -> const DrawCommand&
    { return *std::get<const DrawCommand*>(list.commands[runs[run].first]); };
    for (size_t first = 0; first < runs.size();)
    {
        size_t end = first + 1;
        if (!runs[first].isShared)
        {
            Runner(context, constants, list, runs[first])
                .Run([](const DrawCommand& draw, const RunState& run) { Draw(draw, run); });
            first = end;
            continue;
        }
        while (end < runs.size() && runs[end].isShared && HaveSameTargets(firstDraw(first), firstDraw(end)))
            ++end;
        const TargetStates& targets = firstDraw(first).state.targets;
        DrawParts(static_cast<uint32_t>(end - first), targets.ofRunner ? context.targets : targets,
                  [&](uint32_t part, const TakeDraw& take)
                  { Runner(context, constants, list, runs[first + part]).Run(take); });
        first = end;
    }
}
} // namespace

void ForgetCommands(RenderCommandBuffer* commands)
{
    CommandLists& all = All();
    const std::lock_guard lock(all.mutex);
    all.lists.erase(commands);
}
} // namespace render

using namespace render;

// 0x82640818, BeginCommandBuffer. The first two tags are the groups of constants that come from the device running it;
// the fetch constants start from nothing.
void D3DDevice_BeginCommandBuffer(D3DDevice* device, RenderCommandBuffer* commands, uint32_t, const uint64_t* tags,
                        const D3DRect* tiles, uint32_t tileCount)
{
    DeviceImpl& impl = ImplOf(device);
    impl.list = NewList(commands);
    impl.commands = commands;
    impl.modelCommand = nullptr;
    impl.motion = nullptr;
    impl.rayNotes = RayNotes::None;
    impl.targets.ofRunner = true;
    std::fill(std::begin(impl.tileMasks), std::end(impl.tileMasks), 0);
    for (uint32_t stage = 0; stage < 2; ++stage)
    {
        impl.changes[stage] = nullptr;
        impl.ownGroups[stage] = tags ? ~tags[stage] : kAllGroups;
    }
    device->dirtyVertexConstants = 0;
    device->dirtyPixelConstants = 0;
    std::memset(device->fetchConstants, 0, sizeof(device->fetchConstants));
    std::fill(std::begin(impl.textures), std::end(impl.textures), D3DTexture{});
    std::fill(std::begin(impl.streams), std::end(impl.streams), StreamState{});

    impl.tiling = tiles && tileCount;
    impl.list->tiled = impl.tiling;
    impl.frameWidth = 0;
    impl.frameHeight = 0;
    for (const D3DRect& tile : std::span(tiles, tiles ? tileCount : 0))
    {
        impl.frameWidth = std::max(impl.frameWidth, tile.x2);
        impl.frameHeight = std::max(impl.frameHeight, tile.y2);
    }
}

// 0x82640DE8, EndCommandBuffer
int32_t D3DDevice_EndCommandBuffer(D3DDevice* device)
{
    DeviceImpl& impl = ImplOf(device);
    if (!impl.list)
        return 0;
    DivideIntoRuns(*impl.list);
    CommandLists& all = All();
    {
        const std::lock_guard lock(all.mutex);
        all.lists[impl.commands] = std::move(impl.list);
    }
    impl.list = nullptr;
    impl.commands = nullptr;
    impl.modelCommand = nullptr;
    std::fill(std::begin(impl.changes), std::end(impl.changes), nullptr);
    return 0;
}

// 0x821F1A78, RunCommandBuffer
void D3DDevice_RunCommandBuffer(D3DDevice* device, const void* commands)
{
    DeviceImpl& impl = ImplOf(device);
    const std::shared_ptr<CommandList> list = FindList(commands);
    if (!list || impl.records)
        return;
    Arena& arena = ArenaFor(impl);
    const RunContext* const context = arena.New(RunContext{
        impl.targets, impl.tileMasks[0], {TakeChanges(impl, kVertexConstants), TakeChanges(impl, kPixelConstants)}});
    list->lastRun = PostJob([list, context] { RunList(*list, *context); });
}
