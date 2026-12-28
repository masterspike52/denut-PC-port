#include "render/shader_bindings.h"

#include <windows.h>

#include <d3d11shader.h>
#include <d3dcompiler.h>
#include <wrl/client.h>

#include <algorithm>
#include <cstring>
#include <string_view>

#include "render/shader_names.h"

namespace render
{
namespace
{
using Microsoft::WRL::ComPtr;

ViewKind ViewOf(const D3D11_SHADER_INPUT_BIND_DESC& texture)
{
    switch (texture.Dimension)
    {
    case D3D_SRV_DIMENSION_TEXTURE2DMS:
        return texture.ReturnType == D3D_RETURN_TYPE_UINT ? ViewKind::StencilMultisample : ViewKind::Multisample;
    case D3D_SRV_DIMENSION_TEXTURE1D:
        return ViewKind::Line;
    case D3D_SRV_DIMENSION_TEXTURE3D:
        return ViewKind::Volume;
    case D3D_SRV_DIMENSION_TEXTURECUBE:
        return ViewKind::Cube;
    case D3D_SRV_DIMENSION_TEXTURE2DARRAY:
        return ViewKind::Array;
    default:
        return ViewKind::Flat;
    }
}

void AddResource(const D3D11_SHADER_INPUT_BIND_DESC& resource, ShaderBindings* out)
{
    const std::string_view name = resource.Name;
    for (uint32_t slot = resource.BindPoint; slot < resource.BindPoint + resource.BindCount; ++slot)
    {
        const auto place = static_cast<uint8_t>(slot);
        switch (resource.Type)
        {
        case D3D_SIT_SAMPLER:
            out->samplers.push_back(SamplerOf(name, place));
            break;
        case D3D_SIT_TEXTURE:
            out->textures.push_back(TextureOf(place, ViewOf(resource)));
            break;
        case D3D_SIT_BYTEADDRESS:
            AddRawView(name, slot, out);
            break;
        case D3D_SIT_UAV_RWBYTEADDRESS:
            out->memory.push_back(MemoryOf(name, slot));
            break;
        default:
            break;
        }
    }
}

// The declaration of b0 has how much of it the code reads, which the reflection doesn't tell.
uint32_t CountFloatConstants(std::span<const uint8_t> code)
{
    constexpr uint32_t kDeclareConstants = 89; // D3D10_SB_OPCODE_DCL_CONSTANT_BUFFER
    constexpr uint32_t kCustomData = 53;
    constexpr uint32_t kNewCode = 0x58454853; // "SHEX"
    constexpr uint32_t kOldCode = 0x52444853; // "SHDR"
    const auto word = [&](size_t at)
    {
        uint32_t value = 0;
        if (at + sizeof(value) <= code.size())
            std::memcpy(&value, code.data() + at, sizeof(value));
        return value;
    };
    const uint32_t chunks = word(28);
    for (uint32_t i = 0; i < chunks; ++i)
    {
        const size_t chunk = word(32 + size_t{i} * 4);
        const uint32_t kind = word(chunk);
        if (kind != kNewCode && kind != kOldCode)
            continue;
        const size_t first = chunk + 8;
        const size_t end = first + size_t{word(first + 4)} * 4;
        for (size_t at = first + 8; at < end;)
        {
            const uint32_t token = word(at);
            const uint32_t opcode = token & 0x7FF;
            if (opcode == kDeclareConstants && word(at + 8) == 0)
                return word(at + 12);
            const uint32_t length = opcode == kCustomData ? word(at + 4) : token >> 24 & 0x7F;
            at += size_t{std::max(length, 1u)} * 4;
        }
    }
    return 0;
}
} // namespace

const ShaderCode kDescribedCode = ShaderCode::Dxbc;

bool ReadShaderBindings(std::span<const uint8_t> code, ShaderBindings* out)
{
    ComPtr<ID3D11ShaderReflection> reflection;
    if (FAILED(::D3DReflect(code.data(), code.size(), IID_PPV_ARGS(reflection.GetAddressOf()))))
        return false;
    D3D11_SHADER_DESC desc;
    if (FAILED(reflection->GetDesc(&desc)))
        return false;
    out->floatConstants = CountFloatConstants(code);
    for (UINT i = 0; i < desc.BoundResources; ++i)
    {
        D3D11_SHADER_INPUT_BIND_DESC resource;
        if (SUCCEEDED(reflection->GetResourceBindingDesc(i, &resource)))
            AddResource(resource, out);
    }

    const bool vertex = D3D11_SHVER_GET_TYPE(desc.Version) == D3D11_SHVER_VERTEX_SHADER;
    for (UINT i = 0; vertex && i < desc.InputParameters; ++i)
    {
        D3D11_SIGNATURE_PARAMETER_DESC parameter;
        if (FAILED(reflection->GetInputParameterDesc(i, &parameter)))
            continue;
        const std::string_view semantic = parameter.SemanticName;
        VertexInput input{std::string(semantic), parameter.SemanticIndex, 0};
        if (semantic == kTessellatorSemantic)
            out->tessellated = true;
        else if (FindUsage(semantic, &input.usage))
            out->inputs.push_back(std::move(input));
    }
    for (UINT i = 0; i < desc.OutputParameters; ++i)
    {
        D3D11_SIGNATURE_PARAMETER_DESC parameter;
        if (FAILED(reflection->GetOutputParameterDesc(i, &parameter)))
            continue;
        out->pointSize |= std::string_view(parameter.SemanticName) == "POINTSIZE";
        if (!vertex && parameter.SystemValueType == D3D_NAME_TARGET)
            out->targets |= 1u << parameter.SemanticIndex;
    }
    return true;
}
} // namespace render
