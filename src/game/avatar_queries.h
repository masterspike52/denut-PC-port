#pragma once

#include <cstdint>

#include "core/array.h"
#include "core/math.h"

struct EntityBones;
struct RenderGraph;
struct ModelTextureBounds;
struct CastHit;

// The sphere at centre, moving by velocity while the point moves by delta: when the point first meets it, up to tMax.
bool Math_IntersectRaySphere(const Vec4* point, const Vec4* delta, const Vec4* centre, float radius,
                             const Vec4* velocity, float tMax, float* out); // 0x821C2960

// The spheres of a model's list from its third word on: each gives its kind in byte 0, its size in byte 1, its slot in
// the instance's masks at 2 and its flags at 4. masks is the instance's sphereMasks.
int32_t ModelSphereList_CastRay(const uint8_t* list, const Matrix44* matrix, const Matrix44* inverse,
                            const EntityBones* bones, const Vec4* from, Vec4* to, uint32_t mask,
                            const uint8_t* masks, CastHit* hit); // 0x822DC410
int32_t ModelSphereList_CastRayAll(const uint8_t* list, const Matrix44* matrix, const Matrix44* inverse,
                            const EntityBones* bones, const Vec4* from, Vec4* to, uint32_t mask,
                            const uint8_t* masks, Array** hits); // 0x822DC570
int32_t ModelSphereList_CastSphere(const uint8_t* list, const Matrix44* matrix, const Matrix44* inverse,
                            const EntityBones* bones, const Vec4* from, Vec4* to, float radius, uint32_t mask,
                            const uint8_t* masks, CastHit* hit); // 0x822DC698
int32_t ModelSphereList_CastSphereAll(const uint8_t* list, const Matrix44* matrix, const Matrix44* inverse,
                             const EntityBones* bones, const Vec4* from, Vec4* to, float radius, uint32_t mask,
                             const uint8_t* masks, Array** hits); // 0x822DC810
int32_t ModelSphereList_OverlapSphere(const uint8_t* list, const Matrix44* matrix, const Matrix44* inverse,
                             const EntityBones* bones, const Vec4* point, float radius, uint32_t mask,
                             const uint8_t* masks, Array** hits); // 0x822DC948

// What off_82107880 has for the kinds of a sphere, by query.
int32_t ModelSphere_CastRay(const uint8_t* entry, const Matrix44* matrix, const Matrix44* inverse,
                         const EntityBones* bones, const Vec4* from, Vec4* to, CastHit* hit); // 0x822DCA38
int32_t ModelSphere_CastRayAll(const uint8_t* entry, const Matrix44* matrix, const Matrix44* inverse,
                         const EntityBones* bones, const Vec4* from, Vec4* to, Array** hits); // 0x822DCC28
int32_t ModelSphere_CastSphere(const uint8_t* entry, const Matrix44* matrix, const Matrix44* inverse,
                         const EntityBones* bones, const Vec4* from, Vec4* to, float radius,
                         CastHit* hit); // 0x822DCE60
int32_t ModelSphere_CastSphereAll(const uint8_t* entry, const Matrix44* matrix, const Matrix44* inverse,
                         const EntityBones* bones, const Vec4* from, Vec4* to, float radius,
                         Array** hits); // 0x822DD0D8
int32_t ModelSphere_OverlapSphere(const uint8_t* entry, const Matrix44* matrix, const Matrix44* inverse,
                         const EntityBones* bones, const Vec4* point, float radius, Array** hits); // 0x822DD5D0

// Fills the hit from the entry: a point on its sphere, both in the entity's space, brought through the matrix.
void ModelSphere_FillHit(CastHit* hit, const uint8_t* entry, const Matrix44* matrix, const Vec4* point,
                   const Vec4* centre, float radius); // 0x822DD480
// Brings the hit's shape, a triangle for kind 0 and a sphere for kind 1, through the matrix.
void CastHit_TransformShape(CastHit* hit, const Matrix44* matrix); // 0x8236F3F0

// The sphere the graph's texture at index is used in, and how far off it still wants that many levels.
const ModelTextureBounds* RenderGraph_GetTextureBounds(const RenderGraph* graph, int32_t index); // 0x82211440
float Texture_GetDistanceForMips(float scale, float levels, float texelScale);               // 0x82BC37F0
float Math_PowEstimate(float base, float exponent); // 0x829FB280, base to the exponent, roughly
