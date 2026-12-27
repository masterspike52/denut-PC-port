#pragma once

#include <cstdint>

struct D3DSurface;
struct D3DTexture;

// The tone mapping state at 0x82DF0860; World_Create copies it.
extern int32_t g_adaptsExposure;
extern float g_targetLuminance;
extern float g_luminanceAdaptRate;
extern float g_luminancePower;
extern float g_neutralExposure;
extern float g_exposureStrength;
extern int32_t g_secondToneSwitch;
extern float flt_82DF087C;
extern float flt_82DF0880;
extern int32_t g_usesToneShares;
extern float g_toneShares[10];
extern float g_adaptedLuminance;      // the adapted luminance
extern float g_toneRunningShares[10]; // the running shares of g_toneShares[1] to [9], from 0 to 1
extern int32_t g_toneTargetIndex;     // the frame's target, 0 or 1
extern D3DTexture* g_toneTextures[2]; // 1/64 of the screen's width and height
extern D3DSurface* g_toneTargets[2];  // their render targets
extern int32_t g_hasToneTargets;      // when set, ToneMapping_CreateTargets releases the two pairs

void ToneMapping_ReducedScreenSize(int32_t shift, int32_t* width, int32_t* height); // 0x822E8B58
void ToneMapping_CreateTargets(); // again for another size, which keeps the state
void ToneMapping_Init();                                                           // 0x822EB8A0
void ToneMapping_DownsampleLuminance();                                            // 0x822EBC28
float ToneMapping_MeasureAverageLuminance();                                       // 0x822EBFF8
void ToneMapping_ApplyExposure(float exposure);                                    // 0x822EC190
void ToneMapping_Render();                                                         // 0x822EBA18
