#pragma once

#include <cstdint>

#include "assets/d3d_buffer.h"
#include "assets/d3d_texture.h"

// What the loaders put where the Xbox's records have a Direct3D resource header: the data in PC form, for the
// renderer to make its own resource from. They stay in the asset's block, in the low heap.

// A shader asset, released right after D3DDevice_Create*Shader gets it, so that must copy what it keeps. In a model it's
// in the shader object itself and the literals are elsewhere; assets/types/shader_record.h has what the offsets lead to.
struct D3DShaderCode
{
    uint32_t flags;             // 0x102A11xx, with bit 0 for a vertex shader
    uint32_t headerSize;        // the literals come after it, then the microcode's place, which nothing on PC reads
    uint32_t physicalSize;      // of the literals and the microcode
    uint32_t shaderAddress;     // 0x0C, the address of the render::ShaderReference for it; 0 in the files
    uint32_t constantTable;     // 0 but in two models' shaders, so constants go by register
    uint32_t definitionsOffset; // the constants the shader brings itself, or 0
    uint32_t programOffset;
    uint32_t unk1C;
    uint32_t unk20;
};
static_assert(sizeof(D3DShaderCode) == 0x24);
