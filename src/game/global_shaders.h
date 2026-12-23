#pragma once

#include <cstdint>

struct D3DVertexShader;
struct D3DPixelShader;
struct D3DVertexDeclaration;

// D3DVERTEXELEMENT9, 12 bytes; a table ends with stream 0xFF.
struct D3DVertexElement
{
    uint16_t stream;
    uint16_t offset;
    uint32_t type;
    uint8_t method;
    uint8_t usage;
    uint8_t usageIndex;
    uint8_t pad;
};

// A static element table and the declaration Frontend_FinishIntro makes from it.
struct VertexDeclarationEntry
{
    const D3DVertexElement* elements;  // 0x00
    D3DVertexDeclaration* declaration; // 0x04
};

constexpr int kGlobalVertexShaderCount = 35;
constexpr int kGlobalPixelShaderCount = 82;
constexpr int kVertexDeclarationCount = 26;

// The "globalVertexShader_%s" and "globalPixelShader_%s" assets, in name table order.
extern D3DPixelShader* g_pixelShaders[kGlobalPixelShaderCount];
extern D3DVertexShader* g_vertexShaders[kGlobalVertexShaderCount];
extern VertexDeclarationEntry g_vertexDeclarations[kVertexDeclarationCount];
extern int32_t g_vertexDeclarationsMade; // set once the declarations are made
extern int32_t g_shadersMade;            // set once the shaders are made

extern const char* const kGlobalVertexShaderNames[kGlobalVertexShaderCount]; // 0x82107468, {index, name}
extern const char* const kGlobalPixelShaderNames[kGlobalPixelShaderCount];   // 0x82107580, {index, name}

// Slots other code reads by address.
extern D3DVertexShader*& g_textureVertexShader;            // "texture"
extern D3DVertexShader*& g_textureX2VertexShader;          // "texturex2"
extern D3DVertexShader*& g_textureAndDepthVertexShader;    // "textureanddepth"
extern D3DPixelShader*& g_regionBorderPixelShader;         // "regionborder"
extern D3DPixelShader*& g_lightRingTexturePixelShader;     // "lightringtexture"
extern D3DPixelShader*& g_lightRingTopPixelShader;         // "lightringtop"
extern D3DVertexShader*& g_textureX4VertexShader;          // "texturex4"
extern D3DVertexShader*& g_textureZOverrideVertexShader;   // "texturezoverride"
extern D3DVertexShader*& g_diffuseVertexShader;            // "diffuse"
extern D3DVertexShader*& g_textureX2ScreenVertexShader;    // "texturex2screenspace"
extern D3DVertexShader*& g_positionVertexShader;           // "position"
extern D3DVertexShader*& g_perturbVertexShader;            // "perturb"
extern D3DVertexShader*& g_perturbScreenVertexShader;      // "perturbscreenspace"
extern D3DVertexShader*& g_pollenVertexShader;             // "pointspritepollen"
extern D3DVertexShader*& g_textureOffsetVertexShader;      // "texturewithoffset"
extern D3DVertexShader*& g_butterflyVertexShader;          // "butterfly"
extern D3DVertexShader*& g_positionTextureLitVertexShader; // "positiontexturelit"
extern D3DPixelShader*& g_solidConstantPixelShader;        // "solidconstant"
extern D3DPixelShader*& g_texturePixelShader;              // "texture"
extern D3DPixelShader*& g_textureDiffusePixelShader;       // "modulatetexturediffuse"
extern D3DPixelShader*& g_textureConstantPixelShader;      // "modulatetextureconstantdiffuse"
extern D3DPixelShader*& g_textureDiffuseConstPixelShader;  // "modulatetexturediffuseandconstant"
extern D3DPixelShader*& g_gaussianBlurPixelShader;         // "gaussianblur"
extern D3DPixelShader*& g_perturbPixelShader;              // "perturb"
extern D3DPixelShader*& g_perturbScreenPixelShader;        // "perturbscreenspace"
extern D3DPixelShader*& g_pollenPixelShader;               // "pointspritepollen"
extern D3DPixelShader*& g_alphaConstColourPixelShader;     // "alphaconstcolour"
extern D3DPixelShader*& g_blendToWhitePixelShader;         // "textureblendtowhite"
extern D3DPixelShader*& g_blendConst2UvsPixelShader;       // "textureblendconst2uvs"
extern D3DPixelShader*& g_scoreboardPixelShader;           // "scoreboard"
extern D3DPixelShader*& g_corruptFullscreenPixelShader;    // "corruptfullscreen"
extern D3DPixelShader*& g_corruptBlockPixelShader;         // "corruptblock"
extern D3DPixelShader*& g_dxt1AsAlphaPixelShader;          // "modulatedxt1asalpha"
extern D3DPixelShader*& g_textureAndDepthPixelShader;      // "textureanddepth"
extern D3DPixelShader*& g_hologramPixelShader;             // "hologram"
extern D3DPixelShader*& g_hologramRaysPixelShader;         // "hologramrays"
extern D3DPixelShader*& g_downsamplePixelShader;           // "downsample"
extern D3DPixelShader*& g_hdrAndBloomFinalPixelShader;     // "hdrandbloomfinalrender"
extern D3DPixelShader*& g_depthOfFieldPixelShader;         // "banjodepthoffield"
extern D3DPixelShader*& g_depthOfFieldFogPixelShader;      // "banjodepthoffieldandfog"
extern D3DPixelShader*& g_quickBlurPixelShader;            // "quickblurxps"
extern D3DPixelShader*& g_quickBlurOffsetPixelShader;      // "quickbluroffsetxps"
extern D3DPixelShader*& g_healthLiquidPixelShader;         // "healthliquid"
extern D3DVertexShader*& g_waterDensityVertexShader;       // "waterphysicsdensityaverage"
extern D3DPixelShader*& g_solidPixelShader;                // "solid"
extern D3DPixelShader*& g_waterAdvectScalarPixelShader;    // "waterphysicsadvectionscalar"
extern D3DPixelShader*& g_waterAdvectVectorPixelShader;    // "waterphysicsadvectionvector"
extern D3DPixelShader*& g_waterDiffuseScalarPixelShader;   // "waterphysicsdiffusionscalar"
extern D3DPixelShader*& g_waterDiffuseVectorPixelShader;   // "waterphysicsdiffusionvector"
extern D3DPixelShader*& g_waterEvictionPixelShader;        // "waterphysicseviction"
extern D3DPixelShader*& g_waterAttenuationPixelShader;     // "waterphysicsattenuation"
extern D3DPixelShader*& g_waterDensityPixelShader;         // "waterphysicsdensityaverage"
extern D3DPixelShader*& g_waterDensityFixPixelShader;      // "waterphysicsdensitycorrection"
extern D3DPixelShader*& g_waterNormalPixelShader;          // "waterphysicsnormal"
extern D3DPixelShader*& g_waterCopyPixelShader;            // "waterphysicscopy"
extern D3DVertexShader*& g_texture25dVertexShader;         // "texture25d"
extern D3DVertexShader*& g_particle3dVertexShader;         // "particle3d"
extern D3DVertexShader*& g_sprite3dSpatialVertexShader;    // "sprite3dspatialtex"
extern D3DPixelShader*& g_sprite3dPixelShader;             // "sprite3d"
extern D3DPixelShader*& g_sprite3dSpatialPixelShader;      // "sprite3dspatialtex"
extern D3DVertexShader*& g_particleNormalMapVertexShader;  // "particlenormalmapped"
extern D3DPixelShader*& g_spriteNormalMapPixelShader;      // "spritenormalmap"
extern D3DPixelShader*& g_separableBlurPixelShader;        // "separablegaussianblur"
extern D3DPixelShader*& g_extractGlowPixelShader;          // "extractglowwithbloom"
extern D3DPixelShader*& g_twoTextureBlendPixelShader;      // "simple2textureblend"
extern D3DPixelShader*& g_glowCompositePixelShader;        // "glowcomposite"
extern D3DPixelShader*& g_glowAntiWhitingPixelShader;      // "glowcompositeantiwhiting"
extern D3DPixelShader*& g_statusDialPixelShader;           // "statusdialcompose"
extern D3DVertexShader*& g_untransformedVertexShader;      // "texturenotransform"
extern D3DVertexShader*& g_textureX3VertexShader;          // "texturex3"
extern D3DPixelShader*& g_addTwoTexturesPixelShader;       // "addtwotextures"
extern D3DPixelShader*& g_gaussianBlurGainPixelShader;     // "gaussianblurwithgain"
extern D3DPixelShader*& g_selectEdgeDetectPixelShader;     // "selectedgedetect"
extern D3DPixelShader*& g_selectDarkeningPixelShader;      // "selectoverlaydarkening"
extern D3DPixelShader*& g_selectDarkenWaterPixelShader;    // "selectoverlaydarkeningunderwater"
extern D3DPixelShader*& g_selectOutlinePixelShader;        // "selectoverlayoutline"
extern D3DPixelShader*& g_selectOutlineWaterPixelShader;   // "selectoverlayoutlineunderwater"
extern D3DPixelShader*& g_selectOutlineSolidPixelShader;   // "selectoverlayoutlinesolid"
extern D3DPixelShader*& g_selectCombinePixelShader;        // "selectcombine"
extern D3DPixelShader*& g_selectCombineFirstPixelShader;   // "selectcombinefirsttime"
extern D3DPixelShader*& g_selectBlurCombinePixelShader;    // "selectblurcombine"
extern D3DPixelShader*& g_selectQuickFixPixelShader;       // "selectquickfix"
extern D3DPixelShader*& g_selectFixApplyPixelShader;       // "selectquickfixapply"
extern D3DPixelShader*& g_depthToSilhouettePixelShader;    // "depthtosilhouette"
extern D3DPixelShader*& g_addFourTexturesPixelShader;      // "addfourtextures"
extern D3DVertexShader*& g_textureX2ColourVertexShader;    // "texturex2colour"
extern D3DVertexShader*& g_positionLitVertexShader;        // "positionlit"
extern D3DPixelShader*& g_checkpointCirclePixelShader;     // "checkpointcircle"
extern D3DPixelShader*& g_checkpointTrailPixelShader;      // "checkpointtrail"
extern D3DVertexShader*& g_textureNormaliseVertexShader;   // "texturenormalise"
extern D3DVertexDeclaration*& g_positionDecl;                 // FLOAT3 position
extern D3DVertexDeclaration*& g_position2ColourTextureDecl;   // FLOAT2 position, COLOR, FLOAT2 texcoord
extern D3DVertexDeclaration*& g_position2ColourDecl;          // FLOAT2 position, COLOR
extern D3DVertexDeclaration*& g_positionTextureDecl;          // FLOAT3 position, FLOAT2 texcoord
extern D3DVertexDeclaration*& g_positionTextureX2Decl;        // FLOAT3 position, two FLOAT2 texcoords
extern D3DVertexDeclaration*& g_positionTextureX3Decl;        // FLOAT3 position, three FLOAT2 texcoords
extern D3DVertexDeclaration*& g_packedPositionTextureDecl;    // a packed 10:10:10 position, HALF2 texcoord
extern D3DVertexDeclaration*& g_position2TextureX2Decl;       // FLOAT2 position, two FLOAT2 texcoords
extern D3DVertexDeclaration*& g_position2TextureX4Decl;       // FLOAT2 position, four FLOAT2 texcoords
extern D3DVertexDeclaration*& g_positionTextureColourDecl;    // FLOAT3 position, FLOAT2 texcoord, COLOR
extern D3DVertexDeclaration*& g_positionTextureColourX2Decl;  // FLOAT3 position, FLOAT2 texcoord, two COLORs
extern D3DVertexDeclaration*& g_positionTextureX2ColourDecl;  // FLOAT3 position, two FLOAT2 texcoords, COLOR
extern D3DVertexDeclaration*& g_positionNormalDecl;           // FLOAT3 position, FLOAT3 normal
extern D3DVertexDeclaration*& g_halfPackedPositionColourDecl; // HALF2 position and texcoord, packed positions, COLOR
extern D3DVertexDeclaration*& g_position2TextureDecl;         // FLOAT2 position, FLOAT2 texcoord
extern D3DVertexDeclaration*& g_positionNormalTextureDecl;    // FLOAT3 position, FLOAT3 normal, FLOAT2 texcoord
