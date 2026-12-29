#pragma once

#include <cstdint>
#include <map>
#include <span>
#include <string_view>
#include <utility>
#include <vector>

#include "render/backend.h"
#include "render/flat_map.h"
#include "render/shader_bindings.h"
#include "render/sharing.h"

// The shaders in src/render/shaders. They were compiled when the game was built and are part of its exe.
namespace render
{
struct MaterialData;

struct Program : ShaderBindings
{
    std::string_view name; // its file's and, unless that's main, its entry point's: "surfaces.Fill"
    Stage stage;
    // Only to be read while there's a ShaderCodeUse for it.
    std::span<const uint8_t> code[kShaderCodeCount];
    std::span<const uint8_t> tested[kShaderCodeCount]; // a pixel shader's with the alpha test
    const Program* general = nullptr; // of a material's version of model.hlsl, model.hlsl itself, which draws the same
    // One that draws the same from the surfaces with several samples that some textures were to be copies of. When those
    // that have one always write a depth, it's the first texture's.
    const Program* ofSamples = nullptr;
    bool isBlank = false; // for vertex shaders that write memory and put nothing on the screen
    bool isForRays = false; // it can only be drawn with together with others that are

    std::span<const uint8_t> Code(ShaderCode kind, bool isTested) const
    {
        return (isTested ? tested : code)[static_cast<size_t>(kind)];
    }
};

// Null when there's none.
const Program* FindProgram(std::string_view name);
const Program* FindMaterialProgram(const MaterialData& material); // model.hlsl itself when there's no version for it
const Program* FindAssetProgram(uint32_t assetId, bool vertex); // what the game's shader asset became

// Has to come before any draw or warming with this kind of code: the materials' programs only have model.hlsl's before.
void OpenMaterials(ShaderCode kind);
uint16_t MaterialsResource(ShaderCode kind); // where the exe has them, for ReadProgramAhead

// For Backend::WarmPixelShaders; the first are those the title and the menu draw with and what the towns wait longest for.
std::vector<std::span<const uint8_t>> AllPixelShaders(ShaderCode kind, uint32_t* firstCount);
std::vector<const Program*> MemoryPrograms(); // the vertex shaders that write memory, few as they are

// Which shader stands for one of the game's: D3DShaderCode::shaderAddress leads to it. Models' shaders have what to draw
// with after it, render::MaterialData or render::ModelVertexData.
struct alignas(16) ShaderReference
{
    const Program* program;
    uint32_t dataBytes;

    const void* Data() const { return dataBytes ? this + 1 : nullptr; }
};
static_assert(sizeof(ShaderReference) == 16);

// The backend's objects for them, made when they're first drawn with. Several threads can ask for them at once while the
// caches are shared.
class ShaderObjects
{
public:
    ShaderObjects(Backend& backend, Sharing& sharing)
        : m_backend(backend), m_sharing(sharing), m_shaders(sharing), m_layouts(sharing)
    {
    }

    ShaderId Get(const Program& program, bool tested = false);
    ShaderId Get(std::string_view name); // it has to be there
    LayoutId Layout(const std::vector<LayoutElement>& elements, ShaderId shader);
    void EndSharing();

private:
    using LayoutKey = std::pair<ShaderId, std::vector<uint32_t>>;

    Backend& m_backend;
    Sharing& m_sharing;
    SharedMap<FlatMap<uintptr_t, ShaderId>> m_shaders; // by where their code is
    SharedMap<std::map<LayoutKey, LayoutId>> m_layouts;
};
} // namespace render
