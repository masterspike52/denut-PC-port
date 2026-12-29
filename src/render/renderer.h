#pragma once

#include <cstdint>
#include <functional>
#include <span>

#include "render/draw_state.h"

struct GammaRamp;
struct RenderCommandBuffer;

// Carries out what the devices ask for, on the GPU. Any thread can call these; the first call of Start has to be done.
// Most only leave a job for the draw thread, but those that return something wait for it.
namespace render
{
struct Program;
struct RayNote;

void SetWantedWindowSize(uint32_t width, uint32_t height); // of the inside of the window that Start opens

enum class BackendKind : uint32_t // as the graphics options keep it
{
    D3D12,
    Vulkan,
    Metal,
};
// Those that this program has, the one it takes by itself first.
constexpr BackendKind kBackendKinds[] = {
#ifdef _WIN32
    BackendKind::D3D12,
#endif
#ifndef __APPLE__
    BackendKind::Vulkan,
#endif
#ifdef DENUT_METAL
    BackendKind::Metal,
#endif
};
void SetWantedBackend(BackendKind kind); // for Start, which takes another when this one doesn't work
BackendKind StartedBackend(); // or the wanted one while there's none yet
bool HasBackendFailed(BackendKind kind);

// Reads what the wanted backend needs of the exe, code and shaders, so that nothing waits for the disk over and over.
void ReadAhead();
// Opens the window and starts the backend. The process ends with a message when neither works.
void Start();

// These and DrawParts do their work at once, so they're for the draw thread's jobs only.
void Clear(const ClearCommand& command);
void Resolve(const ResolveCommand& command);
void Occlude(const ScenePassCommand& command);
// The draws from here up to Reflect are what can mirror the scene, or those of glass alone.
void BeginReflections(const TargetStates& targets, bool isOfGlass);
void Reflect(const ScenePassCommand& command);
void SmoothEdges(const SmoothEdgesCommand& command);
// The scene's draws between these two only give the rays their depths and what they can hit, and have to come again.
// Then the light that the rays found is there for the rest of the frame.
void BeginRayDepths(const RayPassCommand& command);
void NoteRays(std::span<const RayNote> notes); // is only heard between them
void TraceRays();
void MirrorInWater(const RayWaterCommand& command); // after that; nothing is drawn when there's no scene for the rays
void AddSunbeams(const TargetStates& targets); // the same, and nothing without RTX's lighting overhaul
void ShowRays(const TargetStates& targets); // the same, for the debug view
void Draw(const DrawCommand& command, const RunState& run);

// A draw whose pipeline other threads are still making is left out instead of waited for.
uint32_t TakeDrawsLeftOut(); // since the last call

// Draws that all have these targets and write to no memory, put together by several threads at once. draws is called for
// each part, on any of them, to give take the part's draws in order, and calls nothing else here.
using TakeDraw = std::function<void(const DrawCommand& command, const RunState& run)>;
using PartDraws = std::function<void(uint32_t part, const TakeDraw& take)>;
void DrawParts(uint32_t count, const TargetStates& targets, const PartDraws& draws);

// Frames between these two are drawn but not shown, to have on the GPU what they need. Once making new textures and
// buffers has taken this long, draws go without the rest.
void BeginHidden(uint32_t milliseconds);
uint32_t EndHidden(); // how often something was gone without

// Between these two the targets hold the whole screen, and draws' tile masks pick the parts of it they're for.
void BeginTiles(const TargetStates& targets, std::span<const D3DRect> tiles);
void EndTiles();

void Submit(); // when there's enough to be worth it
void Finish(); // waits for the GPU

// From here up to the next Swap a frame may be drawn several times, further on the way each time from where things were
// in the frame before to where they were at that time, by platform::QueryCounter.
void BeginPicture(int64_t time);
bool ShowsPicturesBetween(); // whether the GPU's side does that at all
bool TracesRays();           // the same for what the RTX options need

// Shows the texture for that many sixtieths of a second at least, or for as long as it takes with 0. Returns once the
// swap before this one is done.
void Swap(const D3DTexture& frontBuffer, uint32_t interval);

// Has the texture shown at that time by platform::QueryCounter, for that many of the display's blanks, whatever is drawn
// or waited for until then. There can be PicturesAhead of these; each shows in order, and before what Swap gets later.
uint32_t PicturesAhead(); // 0 when the GPU's side can't
void SwapAhead(const D3DTexture& frontBuffer, uint32_t blanks, int64_t showAt);
void SkipPicturesAfter(int64_t time); // leaves out those of them that would be shown later, until the next SwapAhead

// A material's own shader will be drawn with soon, so it's made before those nothing asked for. Any thread can call it.
void HurryPixelShader(const Program& program);
void PrepareBuffer(const D3DVertexBuffer& buffer); // these two give the GPU its copy ahead of the first draw
void PrepareBuffer(const D3DIndexBuffer& buffer);
void DropContents(const void* memory, uint32_t size); // what the GPU drew there isn't needed any more
void SetLoads(bool loads); // whether a loading screen shows, while which making shaders can have all the processors
void SetGammaRamp(const GammaRamp& ramp);

// Puts what the GPU last drew there in the texture's memory, and waits for it. With recent set, something a few frames
// old will do, and it's only waited for the first time.
void ReadBackTexture(const D3DTexture& texture, uint32_t slice, uint32_t level, bool recent);
void TextureWritten(const D3DTexture& texture, uint32_t slice, uint32_t level);

// Buffers that vertex shaders write to are the GPU's from then on, with what the CPU writes to them copied over.
void NoteExport(const void* data, uint32_t size);
void RequestExport(const void* data);  // asks for its present contents, without waiting
void ReadBackExport(const void* data); // puts the newest ones that have come in memory; waits for the very first

void ForgetCommands(RenderCommandBuffer* commands); // in command_buffer.cpp
} // namespace render
