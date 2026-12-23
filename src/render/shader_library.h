#pragma once

#include <cstdint>
#include <map>
#include <span>
#include <string_view>
#include <unordered_map>
#include <utility>
#include <vector>

#include "render/backend.h"
#include "render/shader_bindings.h"

// The shaders in src/render/shaders. They were compiled when the game was built and are part of its exe.
namespace render
{
struct MaterialData;

struct Program : ShaderBindings
{
    std::string_view name; // its file's and, unless that's main, its entry point's: "surfaces.Fill"
    Stage stage;
    std::span<const uint8_t> code;
    std::span<const uint8_t> tested; // a pixel shader's with the alpha test
    const Program* general = nullptr; // of a material's version of model.hlsl, model.hlsl itself, which draws the same
};

// Null when there's none.
const Program* FindProgram(std::string_view name);
const Program* FindMaterialProgram(const MaterialData& material); // model.hlsl itself when there's no version for it
const Program* FindAssetProgram(uint32_t assetId, bool vertex); // what the game's shader asset became

// The pixel shaders of all models, for Backend::WarmPixelShaders; the first are those the title and the menu draw with.
std::vector<std::span<const uint8_t>> ModelPixelShaders(uint32_t* firstCount);

// Which shader stands for one of the game's: D3DShaderCode::shaderAddress leads to it. Models' shaders have what to draw
// with after it, render::MaterialData or render::ModelVertexData.
struct alignas(16) ShaderReference
{
    const Program* program;
    uint32_t dataBytes;

    const void* Data() const { return dataBytes ? this + 1 : nullptr; }
};
static_assert(sizeof(ShaderReference) == 16);

// The backend's objects for them, made when they're first drawn with.
class ShaderObjects
{
public:
    explicit ShaderObjects(Backend& backend) : m_backend(backend)
    {
    }

    ShaderId Get(const Program& program, bool tested = false);
    ShaderId Get(std::string_view name); // it has to be there
    LayoutId Layout(const std::vector<LayoutElement>& elements, ShaderId shader);

private:
    Backend& m_backend;
    std::unordered_map<const uint8_t*, ShaderId> m_shaders; // by their code
    std::map<std::pair<ShaderId, std::vector<uint32_t>>, LayoutId> m_layouts;
};
} // namespace render
