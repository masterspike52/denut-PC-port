#pragma once

#include <cstdint>

#include "core/array.h"
#include "core/math.h"

struct EntityBones;
struct ModelAsset_10_54;
struct ModelAsset_10_54_148;
struct CastHit;

// The sphere at centre, moving by velocity while the point moves by delta: when the point first meets it, up to tMax.
bool Math_IntersectRaySphere(const Vec4* point, const Vec4* delta, const Vec4* centre, float radius,
                             const Vec4* velocity, float tMax, float* out); // 0x821C2960

// The spheres of a model's list from its third word on: each gives its kind in byte 0, its size in byte 1, its slot in
// the instance's masks at 2 and its flags at 4. masks is the instance's sphereMasks.
int32_t avatar_Slot7_helper(const uint8_t* list, const Matrix44* matrix, const Matrix44* inverse,
                            const EntityBones* bones, const Vec4* from, Vec4* to, uint32_t mask,
                            const uint8_t* masks, CastHit* hit); // 0x822DC410
int32_t avatar_Slot8_helper(const uint8_t* list, const Matrix44* matrix, const Matrix44* inverse,
                            const EntityBones* bones, const Vec4* from, Vec4* to, uint32_t mask,
                            const uint8_t* masks, Array** hits); // 0x822DC570
int32_t avatar_Slot9_helper(const uint8_t* list, const Matrix44* matrix, const Matrix44* inverse,
                            const EntityBones* bones, const Vec4* from, Vec4* to, float radius, uint32_t mask,
                            const uint8_t* masks, CastHit* hit); // 0x822DC698
int32_t avatar_Slot10_helper(const uint8_t* list, const Matrix44* matrix, const Matrix44* inverse,
                             const EntityBones* bones, const Vec4* from, Vec4* to, float radius, uint32_t mask,
                             const uint8_t* masks, Array** hits); // 0x822DC810
int32_t avatar_Slot11_helper(const uint8_t* list, const Matrix44* matrix, const Matrix44* inverse,
                             const EntityBones* bones, const Vec4* point, float radius, uint32_t mask,
                             const uint8_t* masks, Array** hits); // 0x822DC948

// What off_82107880 has for the kinds of a sphere, by query.
int32_t DataRef_82107880(const uint8_t* entry, const Matrix44* matrix, const Matrix44* inverse,
                         const EntityBones* bones, const Vec4* from, Vec4* to, CastHit* hit); // 0x822DCA38
int32_t DataRef_82107884(const uint8_t* entry, const Matrix44* matrix, const Matrix44* inverse,
                         const EntityBones* bones, const Vec4* from, Vec4* to, Array** hits); // 0x822DCC28
int32_t DataRef_82107888(const uint8_t* entry, const Matrix44* matrix, const Matrix44* inverse,
                         const EntityBones* bones, const Vec4* from, Vec4* to, float radius,
                         CastHit* hit); // 0x822DCE60
int32_t DataRef_8210788C(const uint8_t* entry, const Matrix44* matrix, const Matrix44* inverse,
                         const EntityBones* bones, const Vec4* from, Vec4* to, float radius,
                         Array** hits); // 0x822DD0D8
int32_t DataRef_82107890(const uint8_t* entry, const Matrix44* matrix, const Matrix44* inverse,
                         const EntityBones* bones, const Vec4* point, float radius, Array** hits); // 0x822DD5D0

// Fills the hit from the entry: a point on its sphere, both in the entity's space, brought through the matrix.
void Group822DD480(CastHit* hit, const uint8_t* entry, const Matrix44* matrix, const Vec4* point,
                   const Vec4* centre, float radius); // 0x822DD480
// Brings the hit's shape, a triangle for kind 0 and a sphere for kind 1, through the matrix.
void Group822DD480_8236F3F0(CastHit* hit, const Matrix44* matrix); // 0x8236F3F0

// The sphere the graph's texture at index is used in, and how far off it still wants that many levels.
const ModelAsset_10_54_148* avatar_util_82211440(const ModelAsset_10_54* graph, int32_t index); // 0x82211440
float avatar_shared_helper_82BC37F0(float scale, float levels, float texelScale);               // 0x82BC37F0
float avatar_shared_helper_829FB280(float base, float exponent); // 0x829FB280, base to the exponent, roughly
