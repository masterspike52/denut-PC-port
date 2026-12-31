#include "game/global_shaders.h"

D3DPixelShader* g_pixelShaders[kGlobalPixelShaderCount];    // 0x82E18600
D3DVertexShader* g_vertexShaders[kGlobalVertexShaderCount]; // 0x82E18750
int32_t g_vertexDeclarationsMade;                           // 0x82E1874C
int32_t g_shadersMade;                                      // 0x82E18404

D3DVertexShader*& g_textureVertexShader = g_vertexShaders[2];             // 0x82E18758
D3DVertexShader*& g_textureX2VertexShader = g_vertexShaders[5];           // 0x82E18764
D3DVertexShader*& g_textureAndDepthVertexShader = g_vertexShaders[33];    // 0x82E187D4
D3DPixelShader*& g_regionBorderPixelShader = g_pixelShaders[74];          // 0x82E18728
D3DPixelShader*& g_lightRingTexturePixelShader = g_pixelShaders[75];      // 0x82E1872C
D3DPixelShader*& g_lightRingTopPixelShader = g_pixelShaders[77];          // 0x82E18734
D3DVertexShader*& g_textureX4VertexShader = g_vertexShaders[7];           // 0x82E1876C
D3DVertexShader*& g_textureZOverrideVertexShader = g_vertexShaders[9];    // 0x82E18774
D3DVertexShader*& g_diffuseVertexShader = g_vertexShaders[10];            // 0x82E18778
D3DVertexShader*& g_textureX2ScreenVertexShader = g_vertexShaders[11];    // 0x82E1877C
D3DVertexShader*& g_positionVertexShader = g_vertexShaders[13];           // 0x82E18784
D3DVertexShader*& g_perturbVertexShader = g_vertexShaders[21];            // 0x82E187A4
D3DVertexShader*& g_perturbScreenVertexShader = g_vertexShaders[22];      // 0x82E187A8
D3DVertexShader*& g_pollenVertexShader = g_vertexShaders[23];             // 0x82E187AC
D3DVertexShader*& g_textureOffsetVertexShader = g_vertexShaders[27];      // 0x82E187BC
D3DVertexShader*& g_butterflyVertexShader = g_vertexShaders[29];          // 0x82E187C4
D3DVertexShader*& g_positionTextureLitVertexShader = g_vertexShaders[31]; // 0x82E187CC
D3DPixelShader*& g_solidConstantPixelShader = g_pixelShaders[2];          // 0x82E18608
D3DPixelShader*& g_texturePixelShader = g_pixelShaders[3];                // 0x82E1860C
D3DPixelShader*& g_textureDiffusePixelShader = g_pixelShaders[5];         // 0x82E18614
D3DPixelShader*& g_textureConstantPixelShader = g_pixelShaders[6];        // 0x82E18618
D3DPixelShader*& g_textureDiffuseConstPixelShader = g_pixelShaders[7];    // 0x82E1861C
D3DPixelShader*& g_gaussianBlurPixelShader = g_pixelShaders[12];          // 0x82E18630
D3DPixelShader*& g_perturbPixelShader = g_pixelShaders[15];               // 0x82E1863C
D3DPixelShader*& g_perturbScreenPixelShader = g_pixelShaders[16];         // 0x82E18640
D3DPixelShader*& g_pollenPixelShader = g_pixelShaders[17];                // 0x82E18644
D3DPixelShader*& g_healthLiquidPixelShader = g_pixelShaders[78];          // 0x82E18738
D3DPixelShader*& g_alphaConstColourPixelShader = g_pixelShaders[18];      // 0x82E18648
D3DPixelShader*& g_blendToWhitePixelShader = g_pixelShaders[19];          // 0x82E1864C
D3DPixelShader*& g_blendConst2UvsPixelShader = g_pixelShaders[20];        // 0x82E18650
D3DPixelShader*& g_scoreboardPixelShader = g_pixelShaders[50];            // 0x82E186C8
D3DPixelShader*& g_corruptFullscreenPixelShader = g_pixelShaders[51];     // 0x82E186CC
D3DPixelShader*& g_corruptBlockPixelShader = g_pixelShaders[52];          // 0x82E186D0
D3DPixelShader*& g_dxt1AsAlphaPixelShader = g_pixelShaders[36];           // 0x82E18690
D3DPixelShader*& g_textureAndDepthPixelShader = g_pixelShaders[53];       // 0x82E186D4
D3DPixelShader*& g_hologramPixelShader = g_pixelShaders[65];              // 0x82E18704
D3DPixelShader*& g_hologramRaysPixelShader = g_pixelShaders[66];          // 0x82E18708
D3DPixelShader*& g_downsamplePixelShader = g_pixelShaders[68];            // 0x82E18710
D3DPixelShader*& g_hdrAndBloomFinalPixelShader = g_pixelShaders[69];      // 0x82E18714
D3DPixelShader*& g_depthOfFieldPixelShader = g_pixelShaders[10];          // 0x82E18628
D3DPixelShader*& g_depthOfFieldFogPixelShader = g_pixelShaders[11];       // 0x82E1862C
D3DPixelShader*& g_quickBlurPixelShader = g_pixelShaders[25];             // 0x82E18664
D3DPixelShader*& g_quickBlurOffsetPixelShader = g_pixelShaders[26];       // 0x82E18668
D3DVertexShader*& g_texture25dVertexShader = g_vertexShaders[1];          // 0x82E18754
D3DVertexShader*& g_particle3dVertexShader = g_vertexShaders[25];         // 0x82E187B4
D3DVertexShader*& g_sprite3dSpatialVertexShader = g_vertexShaders[26];    // 0x82E187B8
D3DPixelShader*& g_sprite3dPixelShader = g_pixelShaders[22];              // 0x82E18658
D3DPixelShader*& g_sprite3dSpatialPixelShader = g_pixelShaders[23];       // 0x82E1865C
D3DVertexShader*& g_particleNormalMapVertexShader = g_vertexShaders[24];  // 0x82E187B0
D3DPixelShader*& g_spriteNormalMapPixelShader = g_pixelShaders[21];       // 0x82E18654
D3DPixelShader*& g_separableBlurPixelShader = g_pixelShaders[14];         // 0x82E18638
D3DPixelShader*& g_extractGlowPixelShader = g_pixelShaders[29];           // 0x82E18674
D3DPixelShader*& g_twoTextureBlendPixelShader = g_pixelShaders[31];       // 0x82E1867C
D3DPixelShader*& g_glowCompositePixelShader = g_pixelShaders[33];         // 0x82E18684
D3DPixelShader*& g_glowAntiWhitingPixelShader = g_pixelShaders[34];       // 0x82E18688
D3DPixelShader*& g_statusDialPixelShader = g_pixelShaders[35];            // 0x82E1868C
D3DVertexShader*& g_waterDensityVertexShader = g_vertexShaders[20];       // 0x82E187A0
D3DPixelShader*& g_solidPixelShader = g_pixelShaders[1];                  // 0x82E18604
D3DPixelShader*& g_waterAdvectScalarPixelShader = g_pixelShaders[40];     // 0x82E186A0
D3DPixelShader*& g_waterAdvectVectorPixelShader = g_pixelShaders[41];     // 0x82E186A4
D3DPixelShader*& g_waterDiffuseScalarPixelShader = g_pixelShaders[42];    // 0x82E186A8
D3DPixelShader*& g_waterDiffuseVectorPixelShader = g_pixelShaders[43];    // 0x82E186AC
D3DPixelShader*& g_waterEvictionPixelShader = g_pixelShaders[44];         // 0x82E186B0
D3DPixelShader*& g_waterAttenuationPixelShader = g_pixelShaders[45];      // 0x82E186B4
D3DPixelShader*& g_waterDensityPixelShader = g_pixelShaders[46];          // 0x82E186B8
D3DPixelShader*& g_waterDensityFixPixelShader = g_pixelShaders[47];       // 0x82E186BC
D3DPixelShader*& g_waterNormalPixelShader = g_pixelShaders[48];           // 0x82E186C0
D3DPixelShader*& g_waterCopyPixelShader = g_pixelShaders[49];             // 0x82E186C4
D3DVertexShader*& g_untransformedVertexShader = g_vertexShaders[4];       // 0x82E18760
D3DVertexShader*& g_textureX3VertexShader = g_vertexShaders[6];           // 0x82E18768
D3DPixelShader*& g_addTwoTexturesPixelShader = g_pixelShaders[9];         // 0x82E18624
D3DPixelShader*& g_gaussianBlurGainPixelShader = g_pixelShaders[13];      // 0x82E18634
D3DPixelShader*& g_selectEdgeDetectPixelShader = g_pixelShaders[54];      // 0x82E186D8
D3DPixelShader*& g_selectDarkeningPixelShader = g_pixelShaders[55];       // 0x82E186DC
D3DPixelShader*& g_selectDarkenWaterPixelShader = g_pixelShaders[56];     // 0x82E186E0
D3DPixelShader*& g_selectOutlinePixelShader = g_pixelShaders[57];         // 0x82E186E4
D3DPixelShader*& g_selectOutlineWaterPixelShader = g_pixelShaders[58];    // 0x82E186E8
D3DPixelShader*& g_selectOutlineSolidPixelShader = g_pixelShaders[59];    // 0x82E186EC
D3DPixelShader*& g_selectCombinePixelShader = g_pixelShaders[60];         // 0x82E186F0
D3DPixelShader*& g_selectCombineFirstPixelShader = g_pixelShaders[61];    // 0x82E186F4
D3DPixelShader*& g_selectBlurCombinePixelShader = g_pixelShaders[62];     // 0x82E186F8
D3DPixelShader*& g_selectQuickFixPixelShader = g_pixelShaders[63];        // 0x82E186FC
D3DPixelShader*& g_selectFixApplyPixelShader = g_pixelShaders[64];        // 0x82E18700
D3DPixelShader*& g_depthToSilhouettePixelShader = g_pixelShaders[71];     // 0x82E1871C
D3DPixelShader*& g_addFourTexturesPixelShader = g_pixelShaders[72];       // 0x82E18720
D3DVertexShader*& g_textureX2ColourVertexShader = g_vertexShaders[12];    // 0x82E18780
D3DVertexShader*& g_positionLitVertexShader = g_vertexShaders[30];        // 0x82E187C8
D3DPixelShader*& g_checkpointCirclePixelShader = g_pixelShaders[79];      // 0x82E1873C
D3DPixelShader*& g_checkpointTrailPixelShader = g_pixelShaders[80];       // 0x82E18740
D3DVertexShader*& g_textureNormaliseVertexShader = g_vertexShaders[3];    // 0x82E1875C

const char* const kGlobalVertexShaderNames[kGlobalVertexShaderCount] = {
    "modulatetexturediffuse",
    "texture25d",
    "texture",
    "texturenormalise",
    "texturenotransform",
    "texturex2",
    "texturex3",
    "texturex4",
    "texture3d",
    "texturezoverride",
    "diffuse",
    "texturex2screenspace",
    "texturex2colour",
    "position",
    "waterpositiontessellated",
    "waterpositiontessellatednewshore",
    "waterpositiontessellatedprepass",
    "waterpositiontritessellatedprepass",
    "watermeshposition",
    "watermeshpositionuntessellated",
    "waterphysicsdensityaverage",
    "perturb",
    "perturbscreenspace",
    "pointspritepollen",
    "particlenormalmapped",
    "particle3d",
    "sprite3dspatialtex",
    "texturewithoffset",
    "swordtrail",
    "butterfly",
    "positionlit",
    "positiontexturelit",
    "positionviewpos",
    "textureanddepth",
    "whirlparticles",
};

const char* const kGlobalPixelShaderNames[kGlobalPixelShaderCount] = {
    "diffuse",
    "solid",
    "solidconstant",
    "texture",
    "texture3d",
    "modulatetexturediffuse",
    "modulatetextureconstantdiffuse",
    "modulatetexturediffuseandconstant",
    "textureconstantalpha",
    "addtwotextures",
    "banjodepthoffield",
    "banjodepthoffieldandfog",
    "gaussianblur",
    "gaussianblurwithgain",
    "separablegaussianblur",
    "perturb",
    "perturbscreenspace",
    "pointspritepollen",
    "alphaconstcolour",
    "textureblendtowhite",
    "textureblendconst2uvs",
    "spritenormalmap",
    "sprite3d",
    "sprite3dspatialtex",
    "blackdebugfilterxps",
    "quickblurxps",
    "quickbluroffsetxps",
    "edgedetect",
    "blueprintcompose",
    "extractglowwithbloom",
    "extractglowwithbloomcone",
    "simple2textureblend",
    "swordtrail",
    "glowcomposite",
    "glowcompositeantiwhiting",
    "statusdialcompose",
    "modulatedxt1asalpha",
    "newwater",
    "newwaterdebug",
    "newwatershore",
    "waterphysicsadvectionscalar",
    "waterphysicsadvectionvector",
    "waterphysicsdiffusionscalar",
    "waterphysicsdiffusionvector",
    "waterphysicseviction",
    "waterphysicsattenuation",
    "waterphysicsdensityaverage",
    "waterphysicsdensitycorrection",
    "waterphysicsnormal",
    "waterphysicscopy",
    "scoreboard",
    "corruptfullscreen",
    "corruptblock",
    "textureanddepth",
    "selectedgedetect",
    "selectoverlaydarkening",
    "selectoverlaydarkeningunderwater",
    "selectoverlayoutline",
    "selectoverlayoutlineunderwater",
    "selectoverlayoutlinesolid",
    "selectcombine",
    "selectcombinefirsttime",
    "selectblurcombine",
    "selectquickfix",
    "selectquickfixapply",
    "hologram",
    "hologramrays",
    "grassshadowcapture",
    "downsample",
    "hdrandbloomfinalrender",
    "additiveblend",
    "depthtosilhouette",
    "addfourtextures",
    "shadowball",
    "regionborder",
    "lightringtexture",
    "pointsprite",
    "lightringtop",
    "healthliquid",
    "checkpointcircle",
    "checkpointtrail",
    "scanlinexui",
};

namespace
{
// Xbox 360 D3DDECLTYPE values.
constexpr uint32_t kFloat1 = 0x2C83A4;
constexpr uint32_t kFloat2 = 0x2C23A5;
constexpr uint32_t kFloat3 = 0x2A23B9;
constexpr uint32_t kFloat4 = 0x1A23A6;
constexpr uint32_t kColor = 0x182886;
constexpr uint32_t kHalf2 = 0x2C235F;
constexpr uint32_t kHalf4 = 0x1A2360;

// D3DDECLUSAGE values.
constexpr uint8_t kPosition = 0;
constexpr uint8_t kNormal = 3;
constexpr uint8_t kTexCoord = 5;
constexpr uint8_t kColorUsage = 10;

constexpr D3DVertexElement Element(uint16_t offset, uint32_t type, uint8_t usage, uint8_t usageIndex = 0)
{
    return {0, offset, type, 0, usage, usageIndex, 0};
}
constexpr D3DVertexElement kEnd = {0xFF, 0, 0xFFFFFFFF, 0, 0, 0, 0}; // D3DDECL_END

// 0x82D9B4B8 to 0x82D9B9EC, in address order; the 82D9B7AC table comes before the 82D9B7E8 one.
constexpr D3DVertexElement kPositionElements[] = {Element(0, kFloat3, kPosition), kEnd};
constexpr D3DVertexElement kPosition4Elements[] = {Element(0, kFloat4, kPosition), kEnd};
constexpr D3DVertexElement kPosition2ColourTextureElements[] = {Element(0, kFloat2, kPosition), Element(8, kColor, kColorUsage),
                                        Element(12, kFloat2, kTexCoord), kEnd};
constexpr D3DVertexElement kPosition2ColourElements[] = {Element(0, kFloat2, kPosition), Element(8, kColor, kColorUsage), kEnd};
constexpr D3DVertexElement kPositionTextureElements[] = {Element(0, kFloat3, kPosition), Element(12, kFloat2, kTexCoord), kEnd};
constexpr D3DVertexElement kPositionTextureX2Elements[] = {Element(0, kFloat3, kPosition), Element(12, kFloat2, kTexCoord),
                                        Element(20, kFloat2, kTexCoord, 1), kEnd};
constexpr D3DVertexElement kPositionTextureX3Elements[] = {Element(0, kFloat3, kPosition), Element(12, kFloat2, kTexCoord),
                                        Element(20, kFloat2, kTexCoord, 1), Element(28, kFloat2, kTexCoord, 2),
                                        kEnd};
constexpr D3DVertexElement kPosition2Texture3Elements[] = {Element(0, kFloat2, kPosition), Element(8, kFloat3, kTexCoord), kEnd};
constexpr D3DVertexElement kPackedPositionTextureElements[] = {Element(0, 0x2A2087, kPosition), Element(4, kHalf2, kTexCoord), kEnd};
constexpr D3DVertexElement kPositionColourElements[] = {Element(0, kFloat3, kPosition), Element(12, kColor, kColorUsage), kEnd};
constexpr D3DVertexElement kPosition2TextureX2Elements[] = {Element(0, kFloat2, kPosition), Element(8, kFloat2, kTexCoord),
                                        Element(16, kFloat2, kTexCoord, 1), kEnd};
constexpr D3DVertexElement kPosition2TextureX4Elements[] = {Element(0, kFloat2, kPosition), Element(8, kFloat2, kTexCoord),
                                        Element(16, kFloat2, kTexCoord, 1), Element(24, kFloat2, kTexCoord, 2),
                                        Element(32, kFloat2, kTexCoord, 3), kEnd};
constexpr D3DVertexElement kPosition2TextureColourX2Elements[] = {Element(0, kFloat2, kPosition), Element(8, kFloat2, kTexCoord),
                                        Element(16, kColor, kColorUsage), Element(20, kColor, kColorUsage, 1), kEnd};
constexpr D3DVertexElement kPositionX4Elements[] = {Element(0, kFloat3, kPosition), Element(12, kFloat3, kPosition, 1),
                                        Element(24, kFloat3, kPosition, 2), Element(36, kFloat3, kPosition, 3), kEnd};
constexpr D3DVertexElement kPositionX3Elements[] = {Element(0, kFloat3, kPosition), Element(12, kFloat3, kPosition, 1),
                                        Element(24, kFloat3, kPosition, 2), kEnd};
constexpr D3DVertexElement kPosition4ColourTextureX4Elements[] = {Element(0, kFloat4, kPosition),        Element(16, kColor, kColorUsage),
                                        Element(20, kFloat2, kTexCoord),       Element(28, kFloat2, kTexCoord, 1),
                                        Element(36, kFloat2, kTexCoord, 2),    Element(44, kFloat2, kTexCoord, 3),
                                        kEnd};
constexpr D3DVertexElement kPositionTextureColourX2Elements[] = {Element(0, kFloat3, kPosition), Element(12, kFloat2, kTexCoord),
                                        Element(20, kColor, kColorUsage), Element(24, kColor, kColorUsage, 1), kEnd};
constexpr D3DVertexElement kPosition4ColourTextureX2Texture3X2Elements[] = {Element(0, kFloat4, kPosition),        Element(16, kColor, kColorUsage),
                                        Element(20, kFloat2, kTexCoord),       Element(28, kFloat2, kTexCoord, 1),
                                        Element(36, kFloat3, kTexCoord, 2),    Element(48, kFloat3, kTexCoord, 3),
                                        kEnd};
constexpr D3DVertexElement kPositionTextureColourElements[] = {Element(0, kFloat3, kPosition), Element(12, kFloat2, kTexCoord),
                                        Element(20, kColor, kColorUsage), kEnd};
constexpr D3DVertexElement kPositionTextureX2ColourElements[] = {Element(0, kFloat3, kPosition), Element(12, kFloat2, kTexCoord),
                                        Element(20, kFloat2, kTexCoord, 1), Element(28, kColor, kColorUsage), kEnd};
constexpr D3DVertexElement kHalfPackedPositionColourElements[] = {Element(0, kHalf2, kPosition),        Element(4, kHalf2, kTexCoord),
                                        Element(8, 0x2A2187, kPosition, 1),   Element(12, 0x2A2187, kPosition, 2),
                                        Element(16, 0x2A2187, kPosition, 3),  Element(20, kHalf4, kPosition, 4),
                                        Element(28, kColor, kColorUsage),     kEnd};
constexpr D3DVertexElement kPositionTexture1Elements[] = {Element(0, kFloat3, kPosition), Element(12, kFloat1, kTexCoord), kEnd};
constexpr D3DVertexElement kPosition2TextureElements[] = {Element(0, kFloat2, kPosition), Element(8, kFloat2, kTexCoord), kEnd};
constexpr D3DVertexElement kPositionTexture3ColourElements[] = {Element(0, kFloat3, kPosition), Element(12, kFloat3, kTexCoord),
                                        Element(24, kColor, kColorUsage), kEnd};
constexpr D3DVertexElement kPositionNormalElements[] = {Element(0, kFloat3, kPosition), Element(12, kFloat3, kNormal), kEnd};
constexpr D3DVertexElement kPositionNormalTextureElements[] = {Element(0, kFloat3, kPosition), Element(12, kFloat3, kNormal),
                                        Element(24, kFloat2, kTexCoord), kEnd};
} // namespace

VertexDeclarationEntry g_vertexDeclarations[kVertexDeclarationCount] = { // 0x82D9B9F0
    {kPositionElements, nullptr}, {kPosition4Elements, nullptr}, {kPosition2ColourTextureElements, nullptr}, {kPosition2ColourElements, nullptr}, {kPositionTextureElements, nullptr},
    {kPositionTextureX2Elements, nullptr}, {kPositionTextureX3Elements, nullptr}, {kPosition2Texture3Elements, nullptr}, {kPackedPositionTextureElements, nullptr}, {kPositionColourElements, nullptr},
    {kPosition2TextureX2Elements, nullptr}, {kPosition2TextureX4Elements, nullptr}, {kPosition2TextureColourX2Elements, nullptr}, {kPositionX4Elements, nullptr}, {kPositionX3Elements, nullptr},
    {kPosition4ColourTextureX4Elements, nullptr}, {kPosition4ColourTextureX2Texture3X2Elements, nullptr}, {kPositionTextureColourElements, nullptr}, {kPositionTextureColourX2Elements, nullptr}, {kPositionTextureX2ColourElements, nullptr},
    {kHalfPackedPositionColourElements, nullptr}, {kPositionTexture1Elements, nullptr}, {kPosition2TextureElements, nullptr}, {kPositionTexture3ColourElements, nullptr}, {kPositionNormalElements, nullptr},
    {kPositionNormalTextureElements, nullptr},
};

D3DVertexDeclaration*& g_positionDecl = g_vertexDeclarations[0].declaration;                  // 0x82D9B9F4
D3DVertexDeclaration*& g_position2ColourTextureDecl = g_vertexDeclarations[2].declaration;    // 0x82D9BA04
D3DVertexDeclaration*& g_position2ColourDecl = g_vertexDeclarations[3].declaration;           // 0x82D9BA0C
D3DVertexDeclaration*& g_positionTextureDecl = g_vertexDeclarations[4].declaration;           // 0x82D9BA14
D3DVertexDeclaration*& g_positionTextureX2Decl = g_vertexDeclarations[5].declaration;         // 0x82D9BA1C
D3DVertexDeclaration*& g_positionTextureX3Decl = g_vertexDeclarations[6].declaration;         // 0x82D9BA24
D3DVertexDeclaration*& g_packedPositionTextureDecl = g_vertexDeclarations[8].declaration;     // 0x82D9BA34
D3DVertexDeclaration*& g_position2TextureX2Decl = g_vertexDeclarations[10].declaration;       // 0x82D9BA44
D3DVertexDeclaration*& g_position2TextureX4Decl = g_vertexDeclarations[11].declaration;       // 0x82D9BA4C
D3DVertexDeclaration*& g_positionTextureColourDecl = g_vertexDeclarations[17].declaration;    // 0x82D9BA7C
D3DVertexDeclaration*& g_positionTextureColourX2Decl = g_vertexDeclarations[18].declaration;  // 0x82D9BA84
D3DVertexDeclaration*& g_positionTextureX2ColourDecl = g_vertexDeclarations[19].declaration;  // 0x82D9BA8C
D3DVertexDeclaration*& g_positionNormalDecl = g_vertexDeclarations[24].declaration;           // 0x82D9BAB4
D3DVertexDeclaration*& g_halfPackedPositionColourDecl = g_vertexDeclarations[20].declaration; // 0x82D9BA94
D3DVertexDeclaration*& g_position2TextureDecl = g_vertexDeclarations[22].declaration;         // 0x82D9BAA4
D3DVertexDeclaration*& g_positionNormalTextureDecl = g_vertexDeclarations[25].declaration;    // 0x82D9BABC
