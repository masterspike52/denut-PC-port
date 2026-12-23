#pragma once

#include <atomic>
#include <cstdint>

#include "game/global_shaders.h"

struct D3DTexture;

namespace render
{
struct Program;

// First words of the objects made here, which aren't DXGI_FORMATs: D3DSurface_GetDesc is given textures as well.
constexpr uint32_t kSurfaceMagic = 0x53525546;
constexpr uint32_t kDeclarationMagic = 0x44434C52;
constexpr uint32_t kVertexShaderMagic = 0x56534844;
constexpr uint32_t kPixelShaderMagic = 0x50534844;

constexpr uint32_t kMaxStreams = 16;
constexpr uint32_t kMaxDeclarationElements = 32;

// D3DRESOURCETYPEs that D3DResource_Lock is called with.
constexpr uint32_t kLockVertexBuffer = 10;
constexpr uint32_t kLockIndexBuffer = 12;

constexpr uint32_t kLockReadOnly = 0x10; // D3DLOCK_READONLY

// What a surface is, without its place in memory: what draws keep of the ones they go to.
struct SurfaceInfo
{
    uint32_t width; // 0 for no surface
    uint32_t height;
    uint32_t format;  // a D3DFORMAT
    uint32_t samples; // 1, 2 or 4
    uint32_t base;    // the EDRAM tile it starts at
};
} // namespace render

struct D3DSurface
{
    uint32_t magic;
    render::SurfaceInfo info;
};

struct D3DVertexDeclaration
{
    uint32_t magic;
    uint32_t count;
    D3DVertexElement elements[render::kMaxDeclarationElements];
};

// Made by D3DDevice_CreateVertexShader, or at the start of a shader in a model, where 0x368 bytes come before the code.
struct D3DVertexShader
{
    uint32_t magic;
    const render::Program* program;          // null when it's unknown
    const void* data;                        // render::ShaderReference::Data()
    const D3DVertexDeclaration* declaration; // D3DVertexShader_Bind's, for when the device has none
    uint16_t strides[render::kMaxStreams];
};
static_assert(sizeof(D3DVertexShader) <= 0x368);

// The same, with 0x28 bytes before the code in a model.
struct D3DPixelShader
{
    uint32_t magic;
    const render::Program* program;
    const void* data;
};
static_assert(sizeof(D3DPixelShader) <= 0x28);
