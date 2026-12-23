#pragma once

#include <cstdint>

struct TextureRecord;

// The black and white block texture, and the placement MiscTextures_Init derives for it.
extern TextureRecord* g_watermarkTexture;
extern float g_watermarkTwoOverWidth; // 2 over the texture's width
extern float g_watermarkOneOverWidth; // 1 over the texture's width
extern int32_t g_watermarkLeft;
extern int32_t g_watermarkRight; // half of the screen width less 6
extern int32_t g_watermarkTop;
extern int32_t g_watermarkBottom; // half of the screen height less 6

extern int32_t g_watermarkLastCharacter; // the watermark's characters past the first
extern char g_bannerText[0x84]; // the banner text drawn with it

void MiscTextures_Init(); // 0x822ECC20
// The banner, then the watermark: each character's 6-bit code as three 2x1 blocks a bit, scattered over the
// screen's middle and mirrored where the bit is set.
void Game_RenderFrame_helper_822ED0C0(); // 0x822ED0C0
