#pragma once

#include <atomic>
#include <bit>
#include <cstdint>
#include <memory>
#include <variant>
#include <vector>

#include "libraries/d3d.h"
#include "render/draw_state.h"
#include "render/ray_scene.h"
#include "render/resources.h"

namespace render
{
// Some of a command buffer's commands, which can be run without those before them having been gone through.
struct CommandRun
{
    uint32_t first;
    uint32_t count;
    bool isShared; // all draws to the same targets, that write to no memory: other threads can put them together
    const ConstantChanges* before[2]; // all that changed ahead of it, by stage; null for nothing
};

// What a command buffer has recorded.
struct CommandList
{
    using Command = std::variant<const DrawCommand*, const ClearCommand*, const ResolveCommand*>;

    Arena arena; // the commands and all they point at
    std::vector<Command> commands;
    std::vector<CommandRun> runs; // all of the commands, once it's whole
    std::vector<RayNote> rays;
    bool tiled = false; // recorded for the whole screen, and not for whichever tile it's run in
    std::atomic<uint64_t> lastRun{0}; // the last job to run it
};

constexpr uint32_t kVertexConstants = 0;
constexpr uint32_t kPixelConstants = 1;
constexpr uint64_t kAllGroups = ~0ull;

// A device, with what the game never looks at itself. Resources' headers are copied when they're set, as on the Xbox.
struct DeviceImpl : D3DDevice
{
    uint32_t references;
    bool records; // into command buffers, and never draws

    D3DTexture textures[kFetchConstants];
    uint8_t firstLevels[kFetchConstants]; // the most and the least detailed level to use, whatever the texture has
    uint8_t lastLevels[kFetchConstants];
    uint8_t anisotropy[kFetchConstants];
    StreamState streams[kMaxStreams];
    D3DIndexBuffer indices;
    uint32_t boolConstants[8];
    TargetStates targets;
    uint32_t tileMasks[2]; // SetPredication's and SetCommandBufferPredication's
    float pointSizeMax;
    const float (*motion)[4]; // DrawState's, in the arena that the next command goes in
    bool drawsTogether;       // D3DDevice_SetDrawsTogether's
    bool drawsGlow;           // DrawState's isGlow
    RayNotes rayNotes;        // D3DDevice_NoteForRays's
    uint8_t rayMask;

    // The screen drawn a tile at a time, while it is.
    bool tiling;
    const void* tiledTargets[2];
    int32_t frameWidth;
    int32_t frameHeight;

    const ConstantChanges* changes[2]; // the last draw's; null when the next one needs all of them
    uint64_t ownGroups[2];             // those that a command buffer doesn't leave to the device that runs it

    Arena arenas[2]; // of a frame's commands each, while it doesn't record
    uint32_t arena;  // the present frame's
    DrawCommand* waiting; // a draw whose vertices the game is still writing
    std::shared_ptr<CommandList> list; // while recording
    RenderCommandBuffer* commands;

    DrawCommand* modelCommand; // the list's last one with kept models, or null
    KeptDraw* modelDraws;      // its
    uint32_t modelRoom;        // for so many of them
};

DeviceImpl& ImplOf(D3DDevice* device);

// Gives the waiting draw to the draw thread. Everything else that has an order has to come after it.
void FlushDraw(DeviceImpl& device);

// Where the device's next command goes, everything before it being recorded or with the draw thread.
Arena& ArenaFor(DeviceImpl& device);

// What the game has changed of the float constants since the last call, which goes where the next command does.
const ConstantChanges* TakeChanges(DeviceImpl& device, uint32_t stage);

// All of a stage's float constants, four numbers each.
const float* ConstantsOf(const DeviceImpl& device, uint32_t stage);

// A draw of a kept model with the device's states, for the caller to fill in. Only while recording. isSame says that
// nothing was done with the device since the last one of the same kind.
KeptDraw& AddKeptDraw(DeviceImpl& device, bool drawsColours, bool readsShadows, bool isSame);

// The float constants of the device that draws, once these changes are made to them. Only for the draw thread, which has
// to be given all of them in order.
const ConstantBlock* LiveConstants(uint32_t stage, const ConstantChanges* changes);

// Calls copy with the first register, and how many, of each run of groups that the mask has.
template <typename Copy>
void ForEachRun(uint64_t groups, Copy copy)
{
    while (groups)
    {
        const auto first = static_cast<uint32_t>(std::countl_zero(groups));
        const auto count = static_cast<uint32_t>(std::countl_one(groups << first));
        copy(first * kGroupRegisters, count * kGroupRegisters);
        groups = first + count < 64 ? groups & (~0ull >> (first + count)) : 0;
    }
}

// The groups that changed, out of all of a stage's registers.
const ConstantChanges* PackChanges(Arena& arena, uint64_t changed, const float (*values)[4]);
void ApplyChanges(const ConstantChanges& changes, float (*values)[4]);
} // namespace render
