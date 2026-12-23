#pragma once

#include <bit>
#include <cstdint>
#include <memory>
#include <variant>
#include <vector>

#include "libraries/d3d.h"
#include "render/draw_state.h"
#include "render/resources.h"

namespace render
{
// What a command buffer has recorded.
struct CommandList
{
    using Command = std::variant<const DrawCommand*, const ClearCommand*, const ResolveCommand*>;

    Arena arena; // the commands and all they point at
    std::vector<Command> commands;
    bool tiled = false; // recorded for the whole screen, and not for whichever tile it's run in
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

    // The screen drawn a tile at a time, while it is.
    bool tiling;
    const void* tiledTargets[2];
    int32_t frameWidth;
    int32_t frameHeight;

    // The constants as draws take them: remade when the game has changed some.
    ConstantBlock* constants[2];
    ConstantBlock ownConstants[2];
    const ConstantChanges* changes[2]; // while recording
    uint64_t ownGroups[2];             // those that a command buffer doesn't leave to the device that runs it

    Arena arena;          // of the present draw
    DrawCommand* waiting; // a draw whose vertices the game is still writing
    std::shared_ptr<CommandList> list; // while recording
    RenderCommandBuffer* commands;
};

DeviceImpl& ImplOf(D3DDevice* device);

// Carries out the waiting draw. Everything else that has an order has to come after it.
void FlushDraw(DeviceImpl& device);

// The device's float constants as they are now, for one that doesn't record.
const ConstantBlock* CurrentConstants(DeviceImpl& device, uint32_t stage);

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
} // namespace render
