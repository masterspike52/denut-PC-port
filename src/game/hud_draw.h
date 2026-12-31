#pragma once

#include <cstdint>

struct D3DTexture;
struct Entity;
struct HudIndicatorEntry;
struct HudIndicators;
struct HudIndicatorSet;
struct GameWorld;
struct ObjectHealthBadges;
struct TextureRecord;

// g_hudRenderHook: the viewport's badges, crosshair cursor and indicator arrows, drawn over its frame.
void HudIndicators_DrawViewport(void* world, uint32_t unk, uint32_t slot); // 0x821C3C90

// Draws the set's arrows for the player in the slot and puts its icons in the given states.
void HudIndicators_DrawSet(GameWorld* world, HudIndicators* indicators, HudIndicatorSet* set,
                              uint32_t slot); // 0x821C3D38
// Whether the entry's icon shows: within its iconRange of the viewport camera across the ground, or always.
int32_t HudIndicatorEntry_IsIconInRange(const HudIndicatorEntry* entry, uint32_t slot); // 0x82512B98
// The entry's arrow over its object or towards it from the screen's edge, and the type's icon beside it.
void HudIndicators_DrawArrow(GameWorld* world, HudIndicators* indicators,
                                       const HudIndicatorEntry* entry, Entity* ride, uint32_t slot); // 0x82512C88

// The viewport's badges that are on screen: a health gauge when sized, else the health bar texture.
void ObjectHealthBadges_Draw(ObjectHealthBadges* badges, int32_t viewport, float time); // 0x822677A8
// A health bar centred on the point, in layout units: the texture's frame 0 down to the health, frame 1 under it.
void Render_DrawHealthIcon(float x, float y, float scale, int32_t alpha, float health,
                                     const TextureRecord* texture); // 0x82556A50

// The badge's round gauge in a size by size viewport, in layout units: under, the liquid at the health, over, and a
// pulse of over.
void BanjoHealthIndicator_DrawGauge(int32_t x, int32_t y, int32_t size, uint8_t alpha, float health,
                                        const TextureRecord* under, const TextureRecord* over,
                                        const TextureRecord* liquid, const TextureRecord* liquid2,
                                        const TextureRecord* liquid3, int32_t pulse, float time); // 0x825570B8
// A unit quad with the texture (or what's bound) and the alpha; null corners take 0 and 1.
void BanjoHealthIndicator_DrawTexturedQuad(const TextureRecord* texture, uint8_t alpha, const float* uvMin,
                                           const float* uvMax); // 0x82557628
void BanjoHealthIndicator_DrawLiquid(const TextureRecord* mask, const TextureRecord* liquid,
                                      const TextureRecord* liquid2, const TextureRecord* liquid3, uint8_t alpha,
                                      float health, float time); // 0x825577E8
// Blurs the texture at the pulse's alpha and draws it twice the size around (x, y).
void BanjoHealthIndicator_DrawPulseGlow(const TextureRecord* texture, int32_t x, int32_t y, int32_t size,
                                               float pulse, const float* vertexConstants); // 0x82557B48
// Draws the texture half size into a 2 * size target, then box blurs it down twice into dest.
void BanjoHealthIndicator_MakeGlowTexture(const TextureRecord* texture, float pulse, int32_t size,
                                               D3DTexture* dest); // 0x82557EA0

struct ColorVertex;
struct StatusDial;
// Adds a pie slice of the dial between the angles to the triangle list, a triangle to each eighth of a turn.
void StatusDial_AddSliceTriangles(const StatusDial* dial, ColorVertex** vertices, int32_t* triangles,
                                             uint32_t color, float from, float to); // 0x82200770

// The texture scaled about (x, y) of the layout, in a viewport of its own; the full screen viewport goes back after.
void Render_DrawTextureScaledAt(float x, float y, float scale, const TextureRecord* texture); // 0x822EC770
// Binds the texture to the sampler, the frame of a kind 4 one.
void TextureRecord_BindFrame(const TextureRecord* texture, uint32_t sampler, uint32_t frame); // 0x82266CC0
