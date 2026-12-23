#include <algorithm>
#include <cstring>
#include <iterator>
#include <memory>
#include <mutex>
#include <span>
#include <unordered_map>

#include "game/render_passes.h"
#include "render/device.h"
#include "render/renderer.h"

namespace render
{
namespace
{
// By the command buffer's address; the game passes some that aren't really RenderCommandBuffers.
struct CommandLists
{
    std::mutex mutex;
    std::unordered_map<const void*, std::shared_ptr<CommandList>> lists;
};

CommandLists& All()
{
    static CommandLists lists;
    return lists;
}

// A list to record into, with the memory of the command buffer's last one if nobody is running that.
std::shared_ptr<CommandList> NewList(const void* commands)
{
    CommandLists& all = All();
    const std::lock_guard lock(all.mutex);
    std::shared_ptr<CommandList>& list = all.lists[commands];
    std::shared_ptr<CommandList> reused = list && list.use_count() == 1 ? std::move(list) : nullptr;
    list = nullptr;
    if (!reused)
        return std::make_shared<CommandList>();
    reused->arena.Reset();
    reused->commands.clear();
    return reused;
}

std::shared_ptr<CommandList> FindList(const void* commands)
{
    CommandLists& all = All();
    const std::lock_guard lock(all.mutex);
    const auto found = all.lists.find(commands);
    return found == all.lists.end() ? nullptr : found->second;
}

// Runs a command buffer's draws, with what it left open taken from the device that runs it.
class Runner
{
public:
    Runner(DeviceImpl& device, bool tiled) : m_device(device), m_tiled(tiled)
    {
    }

    void Run(const DrawCommand* command)
    {
        DrawCommand draw = *command;
        draw.state.vertex.constants = Complete(kVertexConstants, draw.state.vertex.changes);
        draw.state.pixel.constants = Complete(kPixelConstants, draw.state.pixel.changes);
        SetTargets(draw.state.targets);
        draw.state.inTile = !m_tiled;
        // Recording can't set the first mask, so it's the one that the whole command buffer is run with.
        draw.state.tileMasks[0] = m_device.tileMasks[0];
        Draw(draw);
    }

    void Run(const ClearCommand* command)
    {
        ClearCommand clear = *command;
        SetTargets(clear.targets);
        Clear(clear);
    }

    void Run(const ResolveCommand* command)
    {
        ResolveCommand resolve = *command;
        SetTargets(resolve.targets);
        Resolve(resolve);
    }

private:
    struct Completed
    {
        ConstantBlock block;
        const ConstantChanges* last; // of those in it
    };

    // Every draw comes through here in the order it was recorded in, so nothing that changed is missed.
    const ConstantBlock* Complete(uint32_t stage, const ConstantChanges* changes)
    {
        if (!changes)
            return nullptr;
        std::unique_ptr<Completed>& completed = m_completed[stage];
        if (completed && completed->last == changes)
            return &completed->block;
        if (!completed)
            completed.reset(new Completed{*CurrentConstants(m_device, stage), nullptr});
        completed->last = changes;
        const float (*from)[4] = changes->values;
        ForEachRun(changes->changed,
                   [&](uint32_t first, uint32_t count)
                   {
                       std::memcpy(completed->block.values[first], from, count * sizeof(*from));
                       from += count;
                   });
        completed->block.version = NextConstantVersion();
        return &completed->block;
    }

    void SetTargets(TargetStates& targets) const
    {
        if (targets.ofRunner)
            targets = m_device.targets;
    }

    DeviceImpl& m_device;
    bool m_tiled;
    std::unique_ptr<Completed> m_completed[2];
};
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
void Game_util_82640818(D3DDevice* device, RenderCommandBuffer* commands, uint32_t, const uint64_t* tags,
                        const D3DRect* tiles, uint32_t tileCount)
{
    DeviceImpl& impl = ImplOf(device);
    impl.list = NewList(commands);
    impl.commands = commands;
    impl.targets.ofRunner = true;
    std::fill(std::begin(impl.tileMasks), std::end(impl.tileMasks), 0);
    for (uint32_t stage = 0; stage < 2; ++stage)
    {
        impl.constants[stage] = nullptr;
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
int32_t Game_util_82640DE8(D3DDevice* device)
{
    DeviceImpl& impl = ImplOf(device);
    if (!impl.list)
        return 0;
    CommandLists& all = All();
    {
        const std::lock_guard lock(all.mutex);
        all.lists[impl.commands] = std::move(impl.list);
    }
    impl.list = nullptr;
    impl.commands = nullptr;
    for (ConstantBlock*& block : impl.constants)
        block = nullptr;
    return 0;
}

// 0x821F1A78, RunCommandBuffer
void Game_shared_821F1A78(D3DDevice* device, const void* commands)
{
    DeviceImpl& impl = ImplOf(device);
    const std::shared_ptr<CommandList> list = FindList(commands);
    if (!list || impl.records)
        return;
    FlushDraw(impl);
    Runner runner(impl, list->tiled);
    for (const CommandList::Command& command : list->commands)
        std::visit([&](const auto* what) { runner.Run(what); }, command);
}
