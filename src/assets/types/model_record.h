#pragma once

#include <cstdint>
#include <span>

#include "assets/model_codec.h"

// A model's record, ModelAsset in game/asset_handlers.h, as the installer and the loader lay it out: its .data and
// .stream, its .gpu, its shaders' literals and microcode (zeros once loaded), and the textures it holds itself.
namespace assets
{
constexpr const char* kModelFirstKind = "ModelAsset";
constexpr uint32_t kModelPartAlignment = 32;    // each part starts so, in the order above
constexpr uint32_t kPixelShaderBytes = 0x28;    // of zeros before a shader's header, the Xbox's own object
constexpr uint32_t kVertexShaderBytes = 0x368;

// The structs a model is made of, named as the game's code has them; a numbered one is what that field leads to.
std::span<const ModelCodec::Kind> ModelKinds();
} // namespace assets
