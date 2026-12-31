#include "render/d3dx_shader.h"

#include <atomic>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <new>
#include <string>
#include <string_view>

#include "assets/gpu_data.h"
#include "libraries/d3d.h"
#include "platform/low_address.h"
#include "platform/low_heap.h"
#include "render/shader_library.h"

namespace
{
constexpr int32_t kOutOfMemory = static_cast<int32_t>(0x8007000E); // E_OUTOFMEMORY
constexpr int32_t kInvalidCall = static_cast<int32_t>(0x8876086C); // D3DERR_INVALIDCALL
constexpr int32_t kInvalidData = static_cast<int32_t>(0x88760B59); // D3DXERR_INVALIDDATA

// vtable 0x82008224. Its memory is from the low heap, for the 32-bit addresses in what the compiler returns.
class Buffer final : public D3DXBuffer
{
public:
    Buffer(void* memory, uint32_t bytes) : data(memory), size(bytes)
    {
    }
    Buffer(const Buffer&) = delete;
    Buffer& operator=(const Buffer&) = delete;

    void QueryInterface() override // QueryInterface
    {
    }
    void AddRef() override // AddRef
    {
        ++references;
    }
    // 0x82702F10
    uint32_t Release() override
    {
        const uint32_t left = --references;
        if (!left)
            delete this;
        return left;
    }
    void* GetBufferPointer() override
    {
        return data;
    }
    uint32_t GetBufferSize() override
    {
        return size;
    }

private:
    ~Buffer()
    {
        platform::low_heap::Free(data);
    }

    void* data;
    uint32_t size;
    std::atomic<uint32_t> references = 1;
};

// The two shaders of Klungo's arcade game, without their white space.
constexpr std::string_view kSpriteVertexSource =
    "float4x4matWVP:register(c0);"
    "structVS_IN{float4ObjPos:POSITION;float2TexCoord:TEXCOORD0;};"
    "structVS_OUT{float4ProjPos:POSITION;float2TexCoord:TEXCOORD0;};"
    "VS_OUTmain(VS_INIn){VS_OUTOut;Out.ProjPos=mul(matWVP,In.ObjPos);Out.TexCoord=In.TexCoord;returnOut;}";
constexpr std::string_view kSpritePixelSource =
    "sampler2DtextureSampler:register(s0);float4colour:register(c0);"
    "structPS_IN{float2PixelPos:VPOS;float2UV:TEXCOORD0;};"
    "float4main(PS_INIn):COLOR{float4texelColour=tex2D(textureSampler,In.UV);returntexelColour*colour;}";

std::string WithoutSpace(std::string_view text)
{
    std::string out;
    out.reserve(text.size());
    for (const char c : text)
    {
        if (c != ' ' && c != '\t' && c != '\r' && c != '\n')
            out += c;
    }
    return out;
}

// A record like the assets' shaders have, for D3DDevice_Create*Shader.
struct NamedShader
{
    D3DShaderCode code;
    render::ShaderReference reference;
};

int32_t MakeShader(std::string_view name, D3DXBuffer** out)
{
    constexpr uint32_t kFlags = 0x102A1100;
    const render::Program* const program = render::FindProgram(name);
    if (!program)
        return kInvalidData;
    const int32_t result = D3DXCreateBuffer(sizeof(NamedShader), out);
    if (result < 0)
        return result;
    auto* const shader = new ((*out)->GetBufferPointer()) NamedShader{};
    shader->code.flags = kFlags | (program->stage == render::Stage::Vertex ? 1u : 0u);
    shader->code.headerSize = sizeof(D3DShaderCode);
    shader->code.shaderAddress = platform::LowAddress(&shader->reference);
    shader->reference.program = program;
    return 0;
}
} // namespace

namespace render
{
D3DVertexShader* MakeVertexShader(std::string_view name)
{
    D3DXBuffer* buffer = nullptr;
    if (MakeShader(name, &buffer) < 0)
        return nullptr;
    D3DVertexShader* const shader = D3DDevice_CreateVertexShader(buffer->GetBufferPointer());
    buffer->Release();
    return shader;
}

D3DPixelShader* MakePixelShader(std::string_view name)
{
    D3DXBuffer* buffer = nullptr;
    if (MakeShader(name, &buffer) < 0)
        return nullptr;
    D3DPixelShader* const shader = D3DDevice_CreatePixelShader(buffer->GetBufferPointer());
    buffer->Release();
    return shader;
}
} // namespace render

// 0x82703258, D3DX: D3DXCreateBuffer. The memory starts zeroed here.
int32_t D3DXCreateBuffer(uint32_t size, D3DXBuffer** out)
{
    constexpr size_t kAlignment = 16;
    if (!out)
        return kInvalidCall;
    void* const memory = platform::low_heap::Alloc(size, kAlignment);
    if (!memory)
        return kOutOfMemory;
    std::memset(memory, 0, size);
    auto* const buffer = new (std::nothrow) Buffer(memory, size);
    if (!buffer)
    {
        platform::low_heap::Free(memory);
        return kOutOfMemory;
    }
    *out = buffer;
    return 0;
}

// 0x82702E90, D3DX: D3DXCompileShader. Only the two sources the game has are known, and give the port's shaders for them.
int32_t ShaderCompiler_CompileFromMemory(const char* source, uint32_t length, const void*, void*, const char* entry,
                                         const char* profile, uint32_t, D3DXBuffer** shader, D3DXBuffer** errors,
                                         void** constants)
{
    if (!source || !entry || !profile || !shader)
        return kInvalidCall;
    *shader = nullptr;
    if (errors)
        *errors = nullptr;
    if (constants)
        *constants = nullptr;
    if (std::strcmp(entry, "main") != 0)
        return kInvalidData;
    const std::string text = WithoutSpace({source, length});
    if (std::strcmp(profile, "vs_2_0") == 0 && text == kSpriteVertexSource)
        return MakeShader("picture_vertex.KlungoSprite", shader);
    if (std::strcmp(profile, "ps_2_0") == 0 && text == kSpritePixelSource)
        return MakeShader("picture_pixel.KlungoSprite", shader);
    return kInvalidData;
}
