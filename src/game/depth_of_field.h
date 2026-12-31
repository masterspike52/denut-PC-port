#pragma once

#include <cstdint>

#include "core/math.h"

struct D3DDevice;
struct D3DTexture;

// Blurs a quarter-size copy of the scene through "quickblurxps" then "quickbluroffsetxps" into out, and gives the
// scene viewport's UVs at clip 0 and at clip 2 (one viewport size past its far edge).
D3DTexture* DepthOfField_BlurScene(D3DTexture* out, D3DDevice* device, D3DTexture* scene, float* uvMin,
                                 float* uvMax); // 0x822EA0B8
void DepthOfField_DrawBlurTriangle(const float* uvMin, const float* uvMax, D3DDevice* device); // 0x822EA820
// The focus constants (pixel shader 192 to 194) and the scene, depth and blurred textures on samplers 0 to 2.
void DepthOfField_SetRenderState(int32_t viewport, D3DDevice* device, D3DTexture* scene, D3DTexture* depth,
                          D3DTexture* blurred); // 0x822EA540
// One triangle over the screen through "texturex2": the first UVs uvMin to uvMax, the second 0 to 2.
void DepthOfField_DrawScreenTriangle(const float* uvMin, const float* uvMax, D3DDevice* device); // 0x8225C078
void DepthOfField_RestoreRenderState(D3DDevice* device);                                          // 0x822EA950
// The viewport's depth of field through "banjodepthoffield".
void DepthOfField_Draw(int32_t viewport, D3DTexture* texture, D3DTexture* texture2); // 0x822EA008
// g_environmentConstants's two fog ranges as projected depth: a scale and offset into 0 to 1 for each, packed x, y
// then z, w.
Vec4 Fog_GetDepthFactors(); // 0x8226D880
D3DTexture* Render_GetDepthTextureAsColour(D3DTexture* out); // 0x8225CB70
// The depth of field with fog through "banjodepthoffieldandfog", sampling the depth again on sampler 3.
void DepthOfField_DrawWithFog(int32_t viewport, D3DTexture* texture, D3DTexture* texture2); // 0x8223CE38
