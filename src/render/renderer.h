#pragma once

#include <cstdint>
#include <span>

#include "render/draw_state.h"

struct GammaRamp;
struct RenderCommandBuffer;

// Carries out what the devices ask for, on the GPU. Any thread can call these; the first call of Start has to be done.
namespace render
{
// Opens the window and picks Direct3D 12 or 11. The process ends with a message when neither works.
void Start();

// A draw whose pipeline other threads are still making is left out instead of waited for.
void Draw(const DrawCommand& command);
uint32_t TakeDrawsLeftOut(); // since the last call

// Frames between these two are drawn but not shown, to have on the GPU what they need. Once making new textures and
// buffers has taken this long, draws go without the rest.
void BeginHidden(uint32_t milliseconds);
uint32_t EndHidden(); // how often something was gone without

void Clear(const ClearCommand& command);
void Resolve(const ResolveCommand& command);

// Between these two the targets hold the whole screen, and draws' tile masks pick the parts of it they're for.
void BeginTiles(const TargetStates& targets, std::span<const D3DRect> tiles);
void EndTiles();

void Submit(); // when there's enough to be worth it
void Finish(); // waits for the GPU

// Shows the texture for that many sixtieths of a second at least, or for as long as it takes with 0.
void Swap(const D3DTexture& frontBuffer, uint32_t interval);

// The Klungo games move by the frame, so they ask for this each frame; the next ones are shown at 30 a second.
void HoldFrameRate();
void SetGammaRamp(const GammaRamp& ramp);

// Puts what the GPU last drew there in the texture's memory. With recent set, something a few frames old will do.
void ReadBackTexture(const D3DTexture& texture, uint32_t slice, uint32_t level, bool recent);
void TextureWritten(const D3DTexture& texture, uint32_t slice, uint32_t level);

// Buffers that vertex shaders write to are the GPU's from then on, with what the CPU writes to them copied over.
void NoteExport(const void* data, uint32_t size);
void RequestExport(const void* data);  // asks for its present contents, without waiting
void ReadBackExport(const void* data); // puts the newest ones that have come in memory

void ForgetCommands(RenderCommandBuffer* commands); // in command_buffer.cpp
} // namespace render
