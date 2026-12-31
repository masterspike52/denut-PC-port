#pragma once

#include <cstddef>
#include <cstdint>
#include <vector>

#include "core/math.h"
#include "game/worlds.h"
#include "physics/objects.h"

// Havok Physics, a library the game was linked with: the game's code calls these, and they aren't decompiled code.
// src/physics defines them on Jolt Physics; the port-only ones stand in for what the Xbox inlines.

class HavokCollisionListener;
struct HavokRigidBody;

// Memory and the base system.

// HavokThreadMemory is hkThreadMemory; only what the game touches.
class HavokThreadMemory
{
public:
    virtual void vf0() = 0;
    virtual void vf1() = 0;
    virtual void SetStackArea(void* stack, int32_t size) = 0; // HavokThread_Init passes the 1 MB stack
    virtual void ReleaseCachedMemory() = 0;
    virtual void Destroy(int32_t flags) = 0;

    void* sharedMemory; // 0x10, set by a type-4 job
};
class HavokMemory; // hkPoolMemory on the Xbox
extern thread_local HavokThreadMemory* t_havokThreadMemory; // TLS +0x08, set by hkBaseSystem_initThread
extern HavokMemory* g_sharedHavokMemory; // 0x82DA5020, the hkMemory instance worker threads share
void hkMemory_replaceInstance(HavokMemory* memory); // 0x82920960

// The Xbox builds both inline; these port-only helpers stand in for the native Havok replacement.
HavokMemory* HavokMemory_New();
HavokThreadMemory* hkThreadMemory_New(HavokMemory* memory, int32_t unk);

using HavokErrorReport = void (*)(const char* message, void* object);
void hkBaseSystem_init(HavokMemory* memory, HavokThreadMemory* threadMemory, HavokErrorReport errorReport,
                       void* errorObject);                                                  // 0x82922790
void hkBaseSystem_initThread(HavokThreadMemory* threadMemory);                             // 0x82922418
void hkBaseSystem_quitThread();                                                            // 0x82922440
void hkBaseSystem_quit();                                                                  // 0x829228C8
void HavokMemory_Delete(HavokMemory* memory); // port-only: the Xbox calls the memory's vf0 with 1
void HavokMemory_FreeUnusedPages(HavokMemory* memory); // port-only: the memory's vf11, vf12 and vf13 in turn
void* hkThreadMemory_allocateStack(HavokThreadMemory* memory, int32_t size, int32_t unk);   // 0x8291B6E0
void hkThreadMemory_deallocateStack(HavokThreadMemory* memory, void* stack); // 0x8291B738
void* hkThreadMemory_allocateChunk(HavokThreadMemory* memory, int32_t size, int32_t cls);       // 0x8291B4B0
void hkThreadMemory_deallocateChunk(HavokThreadMemory* memory, void* p, int32_t size, int32_t cls); // 0x8291B530
// Port-only: the stack allocation the Xbox inlines from an hkThreadMemory (top at +0x20, end +0x2C, its vf5 once it
// runs out), and its release (the vf6 once the top is back at +0x28).
void* HavokThreadMemory_PushStack(HavokThreadMemory* memory, int32_t size);
void HavokThreadMemory_PopStack(HavokThreadMemory* memory, void* p);

class HavokError // hkError
{
public:
    virtual void vf0() = 0;
    virtual void vf1() = 0;
    virtual void vf2() = 0;
    virtual int32_t Message(int32_t type, uint32_t id, const char* message, const char* file, int32_t line) = 0;
    virtual void SetEnabled(uint32_t id, bool enabled) = 0; // turns a warning on or off
};
extern HavokError* g_havokError; // 0x82DA5024

// hkStatisticsCollector, replaced natively: BeginObject opens an object's entry and EndObject closes it.
class HavokStatisticsCollector
{
public:
    virtual void vf0() = 0;
    virtual void BeginObject(const char* name, int32_t type, const void* object) = 0;
    virtual void vf2() = 0;
    virtual void vf3() = 0;
    virtual void vf4() = 0;
    virtual void vf5() = 0;
    virtual void EndObject() = 0;
};

// Objects, classes and containers.

void hkReferencedObject_removeReference(void* object);                                     // 0x829673F8
void hkReferencedObject_addReference(void* object);                                        // 0x829673D8

struct HavokClass; // hkClass
extern HavokClass g_convexVerticesShapeClass; // 0x82DA50E4
extern HavokClass g_physicsDataClass;         // 0x82DA7BC4
extern HavokClass g_poweredChainMapperClass;  // 0x82DA7E24, hkpPoweredChainMapper
extern HavokClass g_listShapeClass; // 0x82DA54D4
extern HavokClass g_moppTreeShapeClass;     // 0x82DA55A4
extern HavokClass g_extendedMeshShapeClass; // 0x82DA53E4
extern HavokClass g_vehicleInstanceClass; // 0x82DA8164
const char* hkClass_getName(const HavokClass* cls); // 0x8291DD28, Havok: the class's name
// Port-only: dword_82DA8A74's vf5, then that one's vf3 with the object's vtable and the class.
void HavokRegisterVtable(const void* object, HavokClass* cls);
// Port-only: the class of a Havok object (dword_82DA8A74's vf5, then that one's vf4 with it).
const HavokClass* HavokObject_Class(const void* object);
// An hkRootLevelContainer's object of the class after previous, or its first for null; null when there is none.
void* hkRootLevelContainer_FindObjectByType(void* container, const char* className, const void* previous); // 0x829F5020

void hkArrayUtil__reserve(void* array, int32_t capacity, int32_t elementSize); // 0x8291B878
void hkArrayUtil__reserveMore(void* array, int32_t elementSize); // 0x8291B900

void hkMap_ctor(HavokMap* map);                                                      // 0x8291C048
void hkMap_dtor(HavokMap* map);                                                            // 0x8291C0C8
int32_t hkMap_findKey(HavokMap* map, uintptr_t key);                                       // 0x8291C100
int32_t hkMap_getWithDefault(HavokMap* map, uintptr_t key, intptr_t def);                  // 0x8291C158
void hkMap_removeAt(HavokMap* map, int32_t it);                                            // 0x8291C240
// A Havok map's pairs: one added or changed, and port-only, the slot at an index up to hashMod, false for a free one.
void hkMap_insert(HavokMap* map, uintptr_t key, intptr_t value); // 0x821EEC60
bool HavokMap_Slot(const HavokMap* map, int32_t index, uintptr_t* key, intptr_t* value);

// Math.

void hkVector4_setPerpendicularNormalized(Vec4* out, const Vec4* v); // 0x8291CD70
void hkVector4_setTransformedPos(Vec4* out, const Matrix44* transform, const Vec4* point);      // 0x8291BC20
void hkVector4_setTransformedInversePos(Vec4* out, const Matrix44* transform, const Vec4* point); // 0x8291BC68
void hkVector4_setRotatedDir(Vec4* out, const Matrix44* rotation, const Vec4* direction);       // 0x8291BCB8, Havok
void hkVector4_setMulMatrix3(Vec4* out, const Matrix44* matrix, const Vec4* v); // 0x8291BCF0, Havok
void hkQuaternion_setAxisAngle(Vec4* out, const Vec4* axis, float angle);                     // 0x8291C8A8, Havok
void hkQuaternion_setFromRotation(Vec4* out, const Matrix44* rotation); // 0x8291CBA8, Havok
void hkRotation_setFromQuaternion(Matrix44* out, const Vec4* quaternion); // 0x8291D1A8, Havok: fills r[0] to r[2]
void hkMatrix3_changeBasis(Vec4* matrix, const Matrix44* transform); // 0x8291F278, Havok: a 3x3 by the transform
void hkMatrix3_add(Vec4* matrix, const Vec4* other);                   // 0x8291EFF0
void hkMatrix3_sub(Matrix44* matrix, const Matrix44* other);                         // 0x8291F038
void hkMatrix3_mulColumnsComponentwise(Vec4* matrix, const Vec4* scale); // 0x8291F080
void hkMatrix3_setMul(Matrix44* out, const Matrix44* a, const Matrix44* b); // 0x8291F118, r[0] to r[2]
int32_t hkMatrix3_invert(Matrix44* matrix, float epsilon);                           // 0x8291EE00, 0 once it's done
void hkMatrix3_setCrossSkewSymmetric(Matrix44* out, const Vec4* v); // 0x8291ED70, the matrix that crosses v with a vector
void hkTransform_setMul(Matrix44* out, const Matrix44* a, const Matrix44* b);        // 0x8291D6D0
void hkTransform_setMulInverseMul(Matrix44* out, const Matrix44* a, const Matrix44* b); // 0x8291D788, b in a's space
void hkTransform_setInverse(Matrix44* out, const Matrix44* transform);                  // 0x8291D650
void Transform_CopyOutSetHomogeneousW(const Matrix44* in, Matrix44* out); // 0x8291D4B8, Havok: w is 0, 0, 0, 1
// The transform with its rows' w put right: 0 in the first three and 1 in the last.
void Transform_CopyInSetHomogeneousW(Matrix44* out, const Matrix44* transform); // 0x8291D508
void hkUFloat8_assignFloat(uint8_t* out, const float* value); // 0x8291BE30
float HavokUFloat8_Value(uint8_t value); // port-only: the Xbox reads Havok's table at 0x8204F0C8

// Shapes.

struct alignas(16) HavokSphereShape // hkpSphereShape, built on the caller's stack; 0x20 bytes on the Xbox
{
    uint8_t unk00[0x40];
};
void hkpSphereShape_ctor(HavokSphereShape* shape, float radius);                             // 0x8292ACF0
HavokReferencedObject* hkpCapsuleShape_ctor(void* shape, const Vec4& vertexA, const Vec4& vertexB, float radius); // 0x8292BA98
HavokReferencedObject* hkpBoxShape_ctor(void* shape, const Vec4* halfExtents, float radius); // 0x82934918
// 0x8292EBD8: a cylinder from vertexA to vertexB.
HavokReferencedObject* hkpCylinderShape_ctor(void* shape, const Vec4* vertexA, const Vec4* vertexB, float radius,
                                             float padding);
HavokReferencedObject* hkpConvexTranslateShape_ctor(void* shape, HavokReferencedObject* child,
                                                   const Vec4* translation); // 0x8292B3A0, hkpConvexTranslateShape's ctor
HavokReferencedObject* hkpConvexTransformShape_ctor(void* shape, const void* child,
                                                    const Matrix44* transform); // 0x829361E8, hkpConvexTransformShape's

// hkpListShape, as the game's own subclass sees it; the native Havok defines the members declared here.
class HavokListShape : public HavokShape
{
public:
    struct Child
    {
        const HavokShape* shape;
        uint32_t filterInfo;
        bool enabled;
    };

    HavokListShape(HavokReferencedObject* const* shapes, int32_t count); // 0x8292AA18, as hkpListShape_ctor
    ~HavokListShape() override;                                          // 0x829298B8, hkpListShape_dtor

    bool IsContainer() const override { return true; }
    uint32_t FirstKey() const override;
    uint32_t NextKey(uint32_t key) const override;
    const HavokShape* ChildShape(uint32_t key, void* buffer) const override;
    uint32_t ChildFilterInfo(uint32_t key) const override;
    bool IsKeyEnabled(uint32_t key) const override;
    uint32_t KeyOf(const JPH::SubShapeID& id, bool moving, JPH::SubShapeID* rest) const override;
    void DisableKeys(const uint32_t* keys, int32_t count) override;
    bool MovingDiffers() const override;

    std::vector<Child> children; // a child's shape key is its index

protected:
    const JPH::Shape* Build(bool moving) const override;

private:
    mutable uint32_t m_soleKey[2] = {0xFFFFFFFFu, 0xFFFFFFFFu}; // the one child's when Jolt was given no other
};
HavokReferencedObject* hkpListShape_ctor(void* shape, HavokReferencedObject* const* shapes, int32_t count); // 0x8292AA18
void hkpListShape_setCollisionFilterInfo(HavokListShape* shape, int32_t index, uint32_t filterInfo); // 0x829297A8
void hkpListShape_recalcAabbExtents(HavokListShape* shape);                                         // 0x82929638
// Port-only: the shape of the list's index-th child (+0x18, 16 bytes each), and its shape container (+0x10).
HavokReferencedObject* HavokListShape_ChildShape(HavokListShape* shape, int32_t index);
void* HavokListShape_Container(HavokListShape* shape);
int32_t HavokListShape_ChildCount(HavokListShape* shape); // port-only: its children (+0x1C), its container's vf1
// Port-only: bit 2 of a list shape's child's +0x50 word, clear for one that's off.
void HavokListShape_EnableChild(HavokListShape* shape, int32_t index, bool enable);

struct alignas(16) HavokMoppCompilerInput // hkpMoppCompilerInput, at most 0x80 bytes on the Xbox
{
    uint8_t unk00[0x1E];
    uint8_t unk1E; // 0x1E, World_CreateNuttyAcresBackgroundCollision sets it
    uint8_t unk1F;
    uint8_t unk20; // 0x20
    uint8_t unk21[0x5F];
};
void hkpMoppCompilerInput_ctor(HavokMoppCompilerInput* input); // 0x82933A08
HavokReferencedObject* hkpMoppUtility_buildCode(void* container, const HavokMoppCompilerInput* input,
                                                void* unk); // 0x82933ED0
// 0x82934250, Havok: makes the tree shape over the shape collection with the code.
HavokReferencedObject* hkpMoppBvTreeShape_ctor(void* shape, HavokReferencedObject* shapes,
                                                    HavokReferencedObject* code);
// Port-only: copies the MOPP code of source's shape (+0x10's bytes at +0x20, +0x24 of them) over the shape's.
void HavokMoppShape_RestoreCode(void* shape, const void* source);

struct HavokMeshMaterial // what an extended mesh's triangles carry
{
    uint32_t filterInfo; // 0x00
    uint8_t surface;     // 0x04
    uint8_t unk05[3];
    uint32_t flags; // 0x08, flags
};
// A triangle subpart an hkpExtendedMeshShape is given, 0x40 bytes on the Xbox; offsets in comments are its.
struct alignas(16) HavokTrianglesSubpart
{
    uint8_t type;                   // 0x00, 0 for triangles
    uint8_t materialIndexKind;      // 0x01, 1 for 8-bit material indices
    int16_t materialStride;         // 0x02, the material stride
    const uint8_t* materialIndices; // 0x04, the material indices
    uint16_t materialIndexStride;   // 0x08, their stride
    uint16_t materialCount;         // 0x0A, the material count
    const HavokMeshMaterial* materials; // 0x0C, the materials
    int32_t triangleCount;     // 0x10, the triangle count
    const float* vertices;     // 0x14, the vertices
    int32_t vertexStride;      // 0x18, their stride
    int32_t vertexCount;       // 0x1C, the vertex count
    Vec4 extrusion;                // 0x20
    const uint16_t* indices;   // 0x30, the indices
    int32_t indexStride;       // 0x34, a triangle's stride in them
    uint8_t indexKind;         // 0x38, 1 for 16-bit indices
    uint8_t flipsOddTriangles; // 0x39
};
HavokReferencedObject* hkpExtendedMeshShape_ctor(void* shape, float radius, int32_t keyBits); // 0x8292CC40, Havok
// Port-only: the extended mesh shape's vf9, which adds the subpart, and its shape container (+0x10).
void HavokExtendedMeshShape_AddTrianglesSubpart(HavokReferencedObject* shape, const HavokTrianglesSubpart* part);
void* HavokExtendedMeshShape_Container(HavokReferencedObject* shape);
void hkpExtendedMeshShape_computeWeldingInfo(HavokReferencedObject* shape, HavokReferencedObject* tree,
                                             int32_t type); // 0x8292D3E0, Havok
const HavokMeshMaterial* hkpExtendedMeshShape_getMeshMaterial(const void* shape, uint32_t key); // 0x8292C2D8
// Port-only: an extended mesh's shape subparts (+0x58, 64 bytes each; count +0x5C), the point the first shape of one
// gives through its vf15 when it has any (+0x14), and a subpart's shape key (from +0x54 and +0x18).
int32_t HavokExtendedMesh_ShapeSubpartCount(const void* mesh);
bool HavokExtendedMesh_ShapeSubpartPoint(const void* mesh, int32_t index, Vec4* point);
uint32_t HavokExtendedMesh_ShapeSubpartKey(const void* mesh, int32_t index);

// Port-only: a shape's type (+0x0C), a MOPP's collection (+0x34), an object table (+0x70), a triangle's corners
// (+0x20 on), and the extended mesh under a type-11 shape (its vf5, less 16).
int32_t HavokShape_Type(const void* shape);
const void* HavokShape_MoppCollection(const void* shape);
const uint32_t* HavokShape_ObjectTable(const void* shape);
const Vec4* HavokTriangleShape_Vertices(const void* shape);
const void* HavokShape_GetMesh(const void* shape);
// Port-only: what a convex shape has at +0x30: a capsule's second vertex, or the middle of the others' box.
Vec4 HavokShape_LowPoint(const void* shape);
// Port-only: a shape's box through the transform, grown by the tolerance (hkpShape's vf7, getAabb); aabb is {min, max}.
void HavokShape_GetAabb(const void* shape, const Matrix44* transform, float tolerance, Vec4* aabb);
// Port-only: a shape's container (its vf5, null for none) and a container's child shape for the key (its vf5), built
// in buffer (512 bytes) when it must be.
const void* HavokShape_Container(const void* shape);
const void* HavokShapeContainer_ChildShape(const void* container, uint32_t key, void* buffer);
// Port-only: the first and the next shape key of a shape's container (+0x10, its vf2 and vf3), -1 past the last.
uint32_t HavokShape_FirstKey(const void* shape);
uint32_t HavokShape_NextKey(const void* shape, uint32_t key);

// Port-only: the shape a convex translate or transform shape places (+0x18), and by what (+0x20 of either).
const void* HavokConvexTransformShape_Child(const void* shape);
Vec4 HavokConvexTranslateShape_Translation(const void* shape);
Matrix44 HavokConvexTransformShape_Transform(const void* shape);
// hkpConvexVerticesConnectivity's arrays: its faces' vertices back to back, how many each has, and how many faces.
struct HavokConvexConnectivity
{
    const uint16_t* faceVertices;    // 0x00, its +0x08
    const uint8_t* faceVertexCounts; // 0x04, its +0x14
    int32_t faceCount;               // 0x08, its +0x18
};
// Port-only: a convex vertices shape's connectivity (+0x5C), false without one; a vertex of its (its vf13); and
// GetPtr_50 (0x82934D30), its faces' planes.
bool HavokConvexVerticesShape_Connectivity(const void* shape, HavokConvexConnectivity* out);
Vec4 HavokConvexVerticesShape_Vertex(const void* shape, uint16_t index);
const Vec4* HavokConvexVerticesShape_Planes(const void* shape);

// Mass properties.

struct HavokMassProperties // hkpMassProperties
{
    float volume;
    float mass;
    uint8_t unk08[8];
    Vec4 centerOfMass;     // 0x10
    Vec4 inertiaTensor[3]; // 0x20
};
// hkpMassElement, 0x90 bytes on the Xbox: a part's mass properties and where it sits.
struct HavokMassElement
{
    HavokMassProperties properties;
    Matrix44 transform; // 0x50
};
// hkpInertiaTensorComputer's: a sphere's and a capsule's mass properties for the mass.
void hkpInertiaTensorComputer_computeSphere(float radius, float mass, HavokMassProperties* out); // 0x829D40F0
void hkpInertiaTensorComputer_computeCapsule(const Vec4* vertexA, const Vec4* vertexB, float radius, float mass,
                        HavokMassProperties* out); // 0x829D67F8

// Collidables, and what the collision queries take and give. The game derives its own collectors from these bases.

struct alignas(16) HavokCollidable // hkpCollidable, built on the caller's stack
{
    uint8_t unk00[0x50];
};
void hkpCollidable_ctor(HavokCollidable* collidable, const void* shape, const Matrix44* transform,
                        int32_t ownerType); // 0x822BE908
void hkpCollidable_Ctor(HavokCollidable* collidable, const void* shape, const Matrix44* transform); // 0x822AB450
// Port-only: a collidable's filter info (+0x1C) and a group filter's 32 collision masks (+0x34).
void HavokCollidable_SetFilterInfo(HavokCollidable* collidable, uint32_t info);
uint32_t* HavokGroupFilter_Masks(void* filter);
// Port-only: the transform an hkpCollidable's motion (+0x08) points to.
Matrix44* HavokCollidable_Transform(HavokCollidable* collidable);
// Port-only reads the Xbox inlines: an hkpCdBody's shape (+0x00), shape key (+0x04) and parent (+0x0C), and the
// entity owning a root collidable (when its type byte at +0x18 is 1, else null).
const void* HavokCdBody_Shape(const HavokCdBody* body);
uint32_t HavokCdBody_ShapeKey(const HavokCdBody* body);
const HavokCdBody* HavokCdBody_Parent(const HavokCdBody* body);
void* HavokCollidable_Entity(const HavokCdBody* root);
void* HavokCollidable_Phantom(const HavokCdBody* root); // port-only: the phantom owning it (type byte 2), else null
// Port-only: an hkpCdBody's owner (+0x10 holds its offset) whatever its type, an hkpWorldObject's collidable (+0x10),
// an hkpEntity's restitution (+0x88) and its quality (+0x2A).
void* HavokCollidable_Owner(const HavokCdBody* root);
const HavokCdBody* HavokWorldObject_Collidable(const void* object);
float HavokEntity_Restitution(const void* entity);
uint16_t HavokEntity_Quality(const void* entity);

struct HavokRayHit  // hkpShapeRayCastCollectorOutput
{
    Vec4 normal;       // 0x00, the normal
    float hitFraction; // 0x10, the fraction along the ray
};
struct HavokCdPoint // hkpCdPoint
{
    Vec4 position;               // 0x00, the contact point
    Vec4 normal;                 // 0x10, its normal; w is the distance, or a cast's fraction of its path
    const HavokCdBody* castBody; // 0x20, the body cast
    const HavokCdBody* hitBody;  // 0x24, the body hit
};
class HavokRayHitCollector // hkpRayHitCollector
{
public:
    virtual void AddRayHit(const HavokCdBody* body, const HavokRayHit* hit) = 0; // per hit
    virtual ~HavokRayHitCollector() = default; // vf1

    float earlyOutFraction = 1.0f; // 0x04, hits from this fraction on are skipped
};
class HavokCdPointCollector // hkpCdPointCollector
{
public:
    virtual ~HavokCdPointCollector() = default; // vf0, hkpCdPointCollector__dtor on the Xbox
    virtual void AddCdPoint(const HavokCdPoint* point) = 0; // per hit

    float earlyOutDistance = 0.0f; // 0x04, hits from this distance on are skipped
};
class HavokCdBodyPairCollector // hkpCdBodyPairCollector
{
public:
    virtual ~HavokCdBodyPairCollector() = default; // vf0, hkpCdBodyPairCollector__dtor on the Xbox
    virtual void AddCdBodyPair(const HavokCdBody* body, const HavokCdBody* other) = 0; // per overlapping pair

    uint8_t endsEarly = 0; // 0x04, set to end the query early
};
// hkpClosestRayHitCollector; the native Havok defines AddRayHit (0x8292E308 on the Xbox). Offsets in comments are its.
class HavokClosestRayHitCollector : public HavokRayHitCollector
{
public:
    void AddRayHit(const HavokCdBody* body, const HavokRayHit* hit) override;

    uint8_t unk08[8];
    Vec4 normal;                  // 0x10, the hit's normal
    float fraction = 1.0f;        // 0x20, its fraction along the ray
    uint32_t unk24 = 0xFFFFFFFFu; // 0x24
    uint8_t unk28[8];
    uint32_t shapeKeys[8] = {0xFFFFFFFFu}; // 0x30, the shape keys from the root down, -1 after the last
    uint8_t unk50[0x10];
    const HavokCdBody* rootCollidable = nullptr; // 0x60, the root collidable hit, null for none
    uint8_t unk64[0xC];
};
// hkpClosestCdPointCollector; the native Havok defines AddCdPoint.
class HavokClosestCdPointCollector : public HavokCdPointCollector
{
public:
    HavokClosestCdPointCollector() { earlyOutDistance = 3.40282e38f; } // HK_REAL_MAX
    void AddCdPoint(const HavokCdPoint* point) override;

    uint8_t unk08[8];
    Vec4 position;                         // 0x10, the closest point
    Vec4 normal{0.0f, 0.0f, 0.0f, 3.40282e38f}; // 0x20, its normal; w is the distance
    const HavokCdBody* castRoot = nullptr; // 0x30, the cast's root collidable, null for no hit
    uint32_t castShapeKey = 0;             // 0x34, its shape key
    const HavokCdBody* hitRoot = nullptr;  // 0x38, the root collidable hit
    uint32_t hitShapeKey = 0;              // 0x3C, its shape key
};
struct HavokRayCastInput // hkpWorldRayCastInput
{
    Vec4 from;           // 0x00, from
    Vec4 to;             // 0x10, to
    bool usesFilterInfo; // 0x20, filterInfo is used
    uint32_t filterInfo; // 0x24, the collision filter info
};
struct HavokLinearCastInput // hkpLinearCastInput
{
    Vec4 endPosition;          // 0x00, to
    float maxExtraPenetration; // 0x10
    float startTolerance;      // 0x14
};

// Contacts, and what the collision listeners hear of them.

// A contact point (its position, then its normal at 0x10) and its properties, as the game's listeners read them.
struct HavokContactPoint
{
    Vec4 position; // 0x00
    Vec4 normal;   // 0x10
};
struct HavokContactPointProperties
{
    uint8_t solverData[0xC]; // 0x00
    uint8_t friction;        // 0x0C, an hkUFloat8
    uint8_t restitution;     // 0x0D
    uint8_t maxImpulse;      // 0x0E, an hkUFloat8
};
// What an hkpWorld's collision listeners (+0x174) hear of a contact point: the two bodies, the point's properties
// and its status, which 1 rejects.
struct HavokContactPointAddedEvent
{
    const HavokCdBody* bodyA;              // 0x00, body A
    const HavokCdBody* bodyB;              // 0x04, body B
    int32_t type;                          // 0x08, its type
    void* callbackBody;                    // 0x0C, the body whose listener is called
    const HavokContactPoint* contactPoint; // 0x10
    uint8_t unk14[4];
    HavokContactPointProperties* properties; // 0x18
    float separatingSpeed;                   // 0x1C, how fast the bodies part along the normal
    int32_t isRejected; // 0x20
    void* constraint;   // 0x24, the contact constraint
    uint8_t unk28[4];
    void* collisionOutput;   // 0x2C, the collision output; its +0x04 is the constraint owner
};
// And of one it goes on to process.
struct HavokContactPointConfirmedEvent
{
    const HavokCdBody* bodyA; // 0x00, body A
    const HavokCdBody* bodyB; // 0x04, body B
    void* callbackBody;       // 0x08, the body whose listener is called
    const HavokContactPoint* contactPoint;         // 0x0C
    const HavokContactPointProperties* properties; // 0x10
    uint8_t unk14[4];
    float separatingSpeed; // 0x18, how fast the bodies part along the normal; negative as they meet
    int32_t type;          // 0x1C, its type
};
// hkpContactPointRemovedEvent, what a collision listener's contactPointRemovedCallback gets.
struct HavokContactPointRemovedEvent
{
    uint16_t contactPointId; // 0x00, the contact point's id, 0xFFFF for none
    void* unk04;             // 0x04
    void* bodyA;             // 0x08, body A
    void* bodyB;             // 0x0C, body B
    void* callbackBody;      // 0x10, the body whose listener is called
};
// hkpContactProcessEvent, what its contactProcessCallback gets.
struct HavokProcessContactPoint
{
    HavokContactPoint contactPoint; // 0x00
    uint8_t unk20[0x10];
};
struct HavokProcessedContacts
{
    const HavokProcessContactPoint* pointsEnd; // 0x00, one past the last of them
    void* constraintOwner;                     // 0x04, the constraint owner
    HavokProcessContactPoint points[256];      // 0x10
};
struct HavokContactProcessEvent
{
    const HavokCdBody* collidableA;                    // 0x00
    const HavokCdBody* collidableB;                    // 0x04
    void* callbackBody;                                // 0x08
    const HavokProcessedContacts* contacts;            // 0x0C
    HavokContactPointProperties* pointProperties[256]; // 0x10, per contact
    void* contactConstraint;                           // 0x410, the contact constraint
};
// The contact is solved as if the bodies had those masses; the constraint owner is output's +0x04.
void ConstraintModifier_SetMassChange(void* constraint, void* bodyA, void* bodyB, void* output, float massA,
                                      float massB);                                   // 0x82969B68
void* HavokContact_GetConstraint(const HavokContactPointConfirmedEvent* event); // 0x82968AD8, its constraint
// Port-only: the shape key of the body's part at a contact, from its constraint's atom (+0x3C) and body A (+0x58).
// The second key when the shape is of type 10 and that one isn't -1; -1 when the contact keeps none.
uint32_t HavokContact_ShapeKey(void* constraint, const HavokContactPointProperties* properties, const void* body);

// Rigid bodies, entities and world objects.

// hkpRigidBodyCinfo, 0xC0 bytes on the Xbox; offsets in comments are its.
struct HavokRigidBodyCinfo
{
    uint32_t collisionFilterInfo;
    const void* shape;       // 0x04
    uint8_t responseType[2]; // 0x08
    uint16_t contactCallbackDelay; // 0x0A
    uint8_t unk0C[4];
    Vec4 position;              // 0x10
    Vec4 rotation;              // 0x20
    Vec4 linearVelocity;        // 0x30
    Vec4 angularVelocity;       // 0x40
    Vec4 inertiaTensor[3];      // 0x50
    Vec4 centerOfMass;          // 0x80
    float mass;                 // 0x90
    float materialAndLimits[7]; // 0x94
    int8_t motionType;            // 0xB0
    uint8_t deactivationTypes[2]; // 0xB1
    int8_t quality;               // 0xB3
    uint8_t unkB4;
    int8_t contactShapeKeyCount; // 0xB5
    uint8_t unkB6[0xA];
};
void hkpRigidBodyCinfo_ctor(HavokRigidBodyCinfo* info); // 0x8296D258
HavokReferencedObject* hkpRigidBody_ctorWithCinfo(void* body, const HavokRigidBodyCinfo* info); // 0x8296A998
// hkpCharacterRigidBodyCinfo, 0x70 bytes on the Xbox; offsets in comments are its.
struct HavokCharacterRigidBodyCinfo
{
    uint32_t filterInfo; // 0x00, the collision filter info
    const void* shape;   // 0x04, the shape
    uint8_t unk08[8];
    Vec4 position;            // 0x10, the position
    Vec4 rotation;            // 0x20, the rotation
    float mass;               // 0x30, the mass
    float friction;           // 0x34, the friction
    float maxLinearVelocity;  // 0x38, the most linear velocity
    float allowedPenetration; // 0x3C, the allowed penetration
    Vec4 up;                  // 0x40, up
    float maxSlope;           // 0x50, the steepest slope
    float maxForce;           // 0x54, the most force
    float unk58;              // 0x58
    float unk5C;              // 0x5C
    int32_t unk60;            // 0x60
    uint32_t debugColour;     // 0x64, a debug colour
};

void hkpRigidBody_SetMotionType(HavokRigidBody* body, int32_t motionType, int32_t activation,
                                int32_t filterUpdate); // 0x8296AC48
void hkpRigidBody_setLinearVelocity(void* body, const Vec4* velocity); // 0x82223CC0, Havok
void hkpRigidBody_setAngularVelocity(void* body, const Vec4* velocity);                         // 0x82223D78, Havok
float hkpRigidBody_getMass(void* motion);                                      // 0x829670D0, takes the motion
void hkpRigidBody_applyLinearImpulse(void* body, const Vec4* impulse);         // 0x82339068
void hkpRigidBody_setPosition(void* body, const Vec4* position); // 0x8296B078, Havok: its motion's vf12, then an update
void hkpRigidBody_setRotation(void* body, const Vec4* rotation); // 0x8296B0C0, Havok: its motion's vf13, then an update
void hkpRigidBody_setPositionAndRotation(void* body, const Vec4* position, const Vec4* rotation); // 0x8296B108, Havok
void hkpRigidBody_setTransform(void* body, const Matrix44* transform);                     // 0x8296B150, Havok: sets it
void hkpRigidBody_setCenterOfMassLocal(void* body, const Vec4* centre);                            // 0x8296AEA8, its centre of mass
void* hkpRigidBody_getStoredDynamicMotion(void* body); // 0x8296AEF8, a keyframed body's stored motion, or null
void hkpRigidBody_setMass(void* body, float mass); // 0x8296A5A8, Havok: its motion's vf3, the mass
void hkpRigidBody_setInertiaLocal(void* body, const Matrix44* inertia);                       // 0x8296A5E8, sets its inertia
void hkpRigidBody_setInertiaInvLocal(void* body, const Matrix44* inverse);   // 0x8296A600, and its inverse
// The velocities that bring a keyframed body to the place in 1 / inverseTime.
void hkpKeyFrameUtility_applyHardKeyFrame(const Vec4* position, const Vec4* rotation, float inverseTime, void* body); // 0x829DBDC0

Vec4 HavokRigidBody_LinearVelocity(const void* body); // port-only: the hkpRigidBody's linear velocity, +0x1A0
void HavokRigidBody_SetDamping(void* body, float a, float b); // port-only: its linear (+0x184) and angular (+0x188)
float HavokRigidBody_LinearDamping(const void* body); // port-only: the floats HavokRigidBody_SetDamping sets
float HavokRigidBody_AngularDamping(const void* body);
void HavokRigidBody_SetShape(void* body, HavokReferencedObject* shape); // port-only: the hkpRigidBody's vf3
Vec4 HavokRigidBody_CenterOfMass(const void* body); // port-only: an hkpRigidBody's centre of mass, +0x130
// Port-only: an hkpRigidBody's Y and Z axes (+0xF0 and +0x100).
Vec4 HavokRigidBody_AxisY(const void* body);
Vec4 HavokRigidBody_AxisZ(const void* body);
// Port-only: an hkpRigidBody's transform (+0xE0), its angular velocity (+0x1B0) and its rotation, the quaternion at
// +0x150.
Matrix44 HavokRigidBody_Transform(const void* body);
Vec4 HavokRigidBody_AngularVelocity(const void* body);
Vec4 HavokRigidBody_Rotation(const void* body);
// Port-only: an hkpRigidBody's previous and local centres of mass (+0x120, +0x160), delta angle (+0x170) and inverse
// inertia and mass (+0x190), and an hkpEntity's friction (+0x84).
Vec4 HavokRigidBody_PreviousCenterOfMass(const void* body);
Vec4 HavokRigidBody_CenterOfMassLocal(const void* body);
Vec4 HavokRigidBody_DeltaAngle(const void* body);
Vec4 HavokRigidBody_InverseInertiaAndMass(const void* body);
float HavokEntity_Friction(const void* entity);

int32_t hkpEntity_GetNumConstraints(void* entity);                // 0x8295DD38
void* hkpEntity_GetConstraint(void* entity, int32_t index);       // 0x8295DD48, an hkpConstraintInstance
void hkpEntity_Activate(void* entity);                                         // 0x8295DAE0
void hkpEntity_ActivateOrQueue(void* entity);                     // 0x8295DC78
bool hkpEntity_IsActive(void* entity);                            // 0x8295D880, Havok; the Xbox gives a bool by pointer
void hkpEntity_Deactivate(void* entity);                         // 0x8295DB70, Havok: deactivates its island
void hkpRigidBody_SetDeactivatorType(void* entity, int32_t deactivatorType); // 0x8296A518, Havok: resets the motion at +0xD0
void hkpEntity_AddCollisionListener(void* entity, void* listener);           // 0x8295DF88
void hkpEntity_RemoveCollisionListener(void* entity, void* listener); // 0x8295DA48
// Port-only: drops the nulls removing a listener leaves in an hkpEntity's listener array (+0x1F0).
void HavokEntity_CompactCollisionListeners(void* entity);

Vec4 HavokEntity_CenterOfMass(const void* entity); // port-only: the hkpEntity's centre of mass, +0x130
Vec4 HavokEntity_Position(const void* entity);     // port-only: its motion's position, +0x110
// Port-only: an hkpEntity's world (+0x08) and its motion (+0xD0).
void* HavokEntity_World(void* entity);
void* HavokEntity_Motion(void* entity);
uint8_t HavokEntity_MotionType(const void* entity); // port-only: an hkpEntity's motion type (the byte at +0xD8)
// Port-only: sets an hkpEntity's user data (+0x0C), its owner, and its name at +0x70.
void HavokEntity_SetUserData(void* entity, void* value);
void HavokEntity_SetName(void* entity, const char* name);
const char* HavokEntity_Name(const void* entity); // port-only: an hkpEntity's name (+0x70)
void HavokEntity_SetFrictionAndRestitution(void* entity, float friction, float restitution); // port-only: +0x84, +0x88
void HavokEntity_SetContactCallbackDelay(void* entity, uint16_t value); // port-only: the hkpEntity's +0x96
void HavokEntity_SetQuality(void* entity, uint16_t value); // port-only: an hkpRigidBody's quality (+0x2A)
uint32_t HavokEntity_FilterInfo(const void* entity); // port-only: an hkpEntity's collision filter info (+0x2C)
void HavokEntity_SetFilterInfo(void* entity, uint32_t info); // port-only: an hkpEntity's filter info (+0x2C) set
void HavokEntity_SetFilterInfoWord(void* entity, int32_t value); // port-only: the filter info word at +0x2C
// Port-only: an entity's user data (+0x0C), its shape (+0x10) and whether its properties (+0x74) hold key.
void* HavokEntity_UserData(void* entity);
const void* HavokEntity_Shape(void* entity);
bool HavokEntity_HasProperty(void* entity, uint32_t key);
void* HavokEntity_PropertyPointer(void* entity, uint32_t key); // the pointer its property with key holds, else null
uint32_t HavokEntity_PropertyValue(void* entity, uint32_t key); // port-only: the property's low word, else 0
void HavokEntity_ClearProperties(void* entity); // port-only: empties an entity's properties (+0x74)
// Havok: a rigid body's motion's applyPointImpulse, its vtable's +0x4C.
void HavokEntity_ApplyPointImpulse(void* entity, const Vec4* impulse, const Vec4* point);
// Havok: likewise its applyForce at a point, +0x54.
void HavokEntity_ApplyForceAt(void* entity, float time, const Vec4* force, const Vec4* point);

void hkpWorldObject_AddProperty(void* object, uint32_t key, uint64_t value); // 0x82967450
void hkpWorldObject_EditProperty(void* object, uint32_t key, uint64_t value); // 0x82967598
void hkpWorldObject_RemoveProperty(uint64_t* out, void* object, uint32_t key); // 0x829674E0, Havok
void HavokWorldObject_SetUserData(void* object, void* userData); // port-only: an hkpWorldObject's user data (+0x0C)

// Motions.

void hkpMotion_approxTransformAt(void* motion, float time, Matrix44* out); // 0x82967110, Havok: the motion's transform then
void HavokMotion_GetInertiaLocal(void* motion, Matrix44* out); // port-only: the motion's vf5, which also fills a 3x3
void HavokMotion_GetInertiaWorld(void* motion, Matrix44* out); // port-only: its vf6, which fills a 3x3 (r[0] to r[2])
void HavokMotion_ApplyPointImpulse(void* motion, const Vec4* impulse, const Vec4* point); // port-only: the motion's vf19
void HavokMotion_ApplyAngularImpulse(void* motion, const Vec4* impulse);                    // port-only: the motion's vf20
// Port-only: an hkpMotion's vf22 and vf23 with a step length and a vector.
void HavokMotion_ApplyForce(void* motion, float deltaTime, const Vec4* v);
void HavokMotion_ApplyTorque(void* motion, float deltaTime, const Vec4* v);
// Port-only: an hkpMotion's vf9, which fills a 3x3 (r[0] to r[2]), its vf16 and vf17 with a velocity, and its vf21
// with a step length, a force and the point it acts at.
void HavokMotion_GetInverseInertiaLocal(void* motion, Matrix44* out);
void HavokMotion_SetLinearVelocity(void* motion, const Vec4* velocity);
void HavokMotion_SetAngularVelocity(void* motion, const Vec4* velocity);
void HavokMotion_ApplyPointForce(void* motion, float deltaTime, const Vec4* force, const Vec4* point);
// Port-only: an hkpMotion's inverse inertia (+0xC0), whose w is one over its mass, and its vf10, which fills a 3x3.
Vec4 HavokMotion_InverseInertiaAndMass(const void* motion);
void HavokMotion_GetInverseInertiaWorld(void* motion, Matrix44* out);

// Phantoms.

// hkpAabbPhantom, as the game's own subclass sees it; the native Havok defines the members declared here.
class HavokAabbPhantom : public physics::Phantom
{
public:
    HavokAabbPhantom(const Vec4* aabb, uint32_t collisionFilterInfo); // 0x8296C348, as hkpAabbPhantom_ctor
    ~HavokAabbPhantom() override = default;                            // 0x8296C020, hkpAabbPhantom_dtor
    virtual void AddOverlappingCollidable(const HavokCdBody* collidable); // 0x8296BE30, addOverlappingCollidable
    virtual void RemoveOverlappingCollidable(const HavokCdBody* collidable); // 0x8296BEB0, removeOverlappingCollidable

    uint32_t PhantomType() const override { return 0; }
    HavokReferencedObject* ClonePhantom() const override;
    void WorldBox(Vec4* aabb) const override;
    void OverlapAdded(const HavokCdBody* other) override { AddOverlappingCollidable(other); }
    void OverlapRemoved(const HavokCdBody* other) override { RemoveOverlappingCollidable(other); }

    Vec4 box[2]; // 0xA0, its box, {min, max}
};
HavokReferencedObject* hkpAabbPhantom_ctor(void* phantom, const Vec4* aabb, uint32_t collisionFilterInfo); // 0x8296C348, aabb is {min, max}
void hkpAabbPhantom_SetAabb(HavokAabbPhantom* phantom, const Vec4* aabb);      // 0x8296BA68, aabb is {min, max}
// 0x8296BA88 and 0x8296C088, the ray and linear casts against only what overlaps an hkpAabbPhantom.
void hkpAabbPhantom_CastRayWithCollector(void* phantom, const HavokRayCastInput* input,
                                         HavokRayHitCollector* collector);
void hkpAabbPhantom__linearCast(void* phantom, const HavokCollidable* collidable, const HavokLinearCastInput* input,
                                HavokCdPointCollector* collector, HavokCdPointCollector* start);
HavokReferencedObject* hkpSimpleShapePhantom_ctor(void* phantom, const void* shape, const Matrix44* transform,
                                                  uint32_t collisionFilterInfo); // 0x8296CA08
void hkpShapePhantom_setTransform(void* phantom, const Matrix44* transform); // 0x829784F8, moves a shape phantom there

void* HavokPhantom_World(void* phantom); // port-only: an hkpPhantom's world (+0x08)
// Port-only: a phantom's overlapping collidables (+0xC0, count +0xC4), and the owner's +0x0C of the index-th
// one when its type byte (+0x18) is 1, null otherwise.
int32_t HavokPhantom_OverlapCount(void* phantom);
void* HavokPhantom_OverlapUserData(void* phantom, int32_t index);
// Port-only: the index-th collidable overlapping a phantom (+0xC0).
const HavokCdBody* HavokPhantom_OverlapCollidable(void* phantom, int32_t index);
// Port-only: an aabb phantom's box (+0xA0), {min, max}, and a shape phantom's transform (+0xA0).
void HavokPhantom_Aabb(const void* phantom, Vec4* aabb);
Matrix44 HavokPhantom_Transform(const void* phantom);
// Port-only: an hkpEntity's vf6 and an hkpPhantom's vf10, which copy it, and the phantom's vf5, its type.
HavokReferencedObject* HavokEntity_Clone(const void* entity);
HavokReferencedObject* HavokPhantom_Clone(const void* phantom);
uint32_t HavokPhantom_Type(const void* phantom);
void HavokPhantom_GetPenetrationsWithInput(void* phantom, HavokCdBodyPairCollector* collector, const void* input); // port-only: its vf15
// Port-only: an hkpShapePhantom's vf15, getPenetrations with the world's own collision input.
void HavokPhantom_GetPenetrations(void* phantom, HavokCdBodyPairCollector* collector);

// What an hkpPhantomOverlapListener hears. As one is added, isRejected set rejects it; as one is removed, it's set if
// the collidable had been added.
struct HavokCollidableAddedEvent
{
    void* phantom;                 // 0x00, the phantom
    const HavokCdBody* collidable; // 0x04, the collidable
    int32_t isRejected;            // 0x08
};
class HavokPhantomOverlapListener // hkpPhantomOverlapListener
{
public:
    virtual void CollidableAddedCallback(HavokCollidableAddedEvent* event) = 0; // collidableAddedCallback
    virtual void CollidableRemovedCallback(HavokCollidableAddedEvent* event) = 0;
    virtual ~HavokPhantomOverlapListener() = default; // vf2
};
void hkpPhantom_addPhantomOverlapListener(HavokAabbPhantom* phantom, HavokPhantomOverlapListener* listener); // 0x82970E18
void hkpPhantom_removePhantomOverlapListener(HavokAabbPhantom* phantom,
                                             HavokPhantomOverlapListener* listener); // 0x82970D30

// Constraint datas.

// hkpConstraintData, as the game's own subclass sees it; the native Havok defines the members declared here.
// A subclass's vf4 is its type, read through HavokConstraintData_Type.
class HavokConstraintData : public HavokObject
{
public:
    virtual void GetRuntimeInfo(int32_t unk, int32_t* out) = 0;
    virtual void vf6() {}
    virtual void vf7() {}
    virtual void vf8() {}
    virtual void IsBuildJacobianCallbackRequired(bool* out) = 0;
    virtual void vf10() {}
    virtual void GetConstraintInfo(void* info) = 0; // its constraint info

    uint32_t userData = 0; // 0x08, what a constraint instance on it copies to its +0x24
};
void hkpConstraintData_GetConstraintInfoFromAtoms(const void* atoms, int32_t size, void* info); // 0x829771A0
// A copy of the constraint data for the system, or null for a type it doesn't copy.
HavokReferencedObject* hkpConstraintData_Clone(const void* system, void* data); // 0x82351EE8
int32_t HavokConstraintData_Type(void* data); // port-only: the data's vf4 type
uint32_t HavokConstraintData_UserData(const void* data); // port-only: a constraint data's user data (+0x08)
// Port-only: a data's frames in the bodies (+0x20 and +0x60), and the pivots of one that has only those (+0x20 and
// +0x30).
Matrix44 HavokConstraintData_FrameA(const void* data);
Matrix44 HavokConstraintData_FrameB(const void* data);
void HavokConstraintData_Pivots(const void* data, Vec4* pivotA, Vec4* pivotB);

// Constraint datas by the bodies' spaces.
void hkpHingeConstraintData_SetInBodySpace(void* data, const Vec4* pivotA, const Vec4* pivotB, const Vec4* axisA,
                                              const Vec4* axisB); // 0x82976E78, a hinge
void hkpPointToPlaneConstraintData_SetInBodySpace(void* data, const Vec4* pivotA, const Vec4* pivotB,
                                              const Vec4* planeB); // 0x829786D8, a point to plane
void hkpWheelConstraintData_SetInBodySpace(void* data, const Vec4* pivotA, const Vec4* pivotB, const Vec4* axleA,
                                              const Vec4* axleB, const Vec4* suspensionB,
                                              const Vec4* steeringB); // 0x82979070, a wheel
void HavokStiffSpring_SetPivotB(void* data, const Vec4* pivotB); // port-only: a stiff spring's second pivot set
// Port-only: which axis of its second frame a point to plane's normal is (+0xA2), and a wheel's +0xD0, +0x100 and
// +0x110.
int32_t HavokPointToPlane_Axis(const void* data);
void HavokWheel_Axes(const void* data, Vec4* axleA, Vec4* axleB, Vec4* steeringB);

HavokReferencedObject* hkpBallAndSocketConstraintData_ctor(void* data); // 0x829760A0
void hkpBallAndSocketConstraintData_SetInBodySpace(HavokReferencedObject* data, const Vec4* pivotA,
                                                   const Vec4* pivotB);                            // 0x82976028
void hkpBallAndSocketConstraintData_SetInWorldSpace(HavokReferencedObject* data, const Matrix44* transformA,
                                                    const Matrix44* transformB, const Vec4* pivot); // 0x82975FE8

HavokReferencedObject* hkpPrismaticConstraintData_ctor(void* data);                  // 0x8296DC58
void hkpPrismaticConstraintData_SetInBodySpace(HavokReferencedObject* data, const Vec4* pivotA, const Vec4* pivotB,
                                          const Vec4* axisA, const Vec4* axisB, const Vec4* axisAPerp,
                                          const Vec4* axisBPerp); // 0x8296D8A0, its setInBodySpace
// Gives the prismatic constraint data its motor, which it then holds a reference to.
void hkpPrismaticConstraintData_SetMotor(void* data, void* motor); // 0x8296DA10
// Port-only: that data's motor's target (+0xA8) and its limits (+0xC8 and +0xCC).
void HavokPrismatic_SetMotorTarget(void* data, float target);
void HavokPrismatic_SetLimits(void* data, float min, float max);
void HavokPrismatic_SetMaxFrictionForce(void* data, float value); // port-only: its most friction force (+0xB4)
float HavokPrismatic_Position(const void* constraint); // port-only: the float at +0x3C of its runtime, 0 for none
// A prismatic constraint data's motor switch, clearing what the constraint's runtime starts with.
void hkpPrismaticConstraintData_SetMotorEnabled(void* data, void* constraint, bool on); // 0x8296DC08

HavokReferencedObject* hkpLimitedHingeConstraintData_ctor(void* data); // 0x8296E6C8
void hkpLimitedHingeConstraintData_SetInBodySpace(HavokReferencedObject* data, const Vec4* pivotA, const Vec4* pivotB,
                                                  const Vec4* axisA, const Vec4* axisB, const Vec4* axisAPerp,
                                                  const Vec4* axisBPerp); // 0x8296E028
void hkpLimitedHingeConstraintData_SetMotor(void* data, void* motor); // 0x8296E1A8
void hkpLimitedHingeConstraintData_SetMotorEnabled(void* data, void* constraint, bool isEnabled); // 0x8296E678, Havok: a hinge's motor switch
void HavokLimitedHinge_SetAngleLimits(void* data, float min, float max); // port-only: its limits (+0xC4, +0xC8)
// Port-only: a limited hinge data's angle limits (+0xC4, +0xC8).
void HavokLimitedHinge_GetAngleLimits(const void* data, float* min, float* max);
// Port-only: a limited hinge's most friction torque (+0xBC) and target angle (+0xAC).
void HavokLimitedHinge_SetMaxFrictionTorque(void* data, float value);
void HavokLimitedHinge_SetTargetAngle(void* data, float value);
void HavokLimitedHinge_SetMotorTarget(void* data, float target); // port-only: its position motor's target (its +0x18)
bool HavokLimitedHinge_HasMotor(const void* data); // port-only: whether a limited hinge has a motor (+0xB0)
// Port-only: a limited hinge's velocity motor (+0xB0): its forces (+0x0C and +0x10), its target (+0x18) and +0x1C.
void HavokLimitedHinge_SetVelocityMotor(void* data, float minForce, float maxForce, float velocity, bool usesConstraintTarget);
float HavokLimitedHinge_Angle(const void* constraint); // port-only: the float at +0x14 of its runtime, 0 for none

HavokReferencedObject* hkpRagdollLimitsData_ctor(void* data); // 0x82975C90
void hkpRagdollLimitsData_SetInBodySpace(HavokReferencedObject* data, const Vec4* planeA, const Vec4* planeB,
                                         const Vec4* twistA, const Vec4* twistB); // 0x82975920
// Port-only: a ragdoll limits data's cone, plane and twist limits, and the tau all three get.
void HavokRagdollLimits_SetLimits(HavokReferencedObject* data, float coneMax, float planeMin, float planeMax, float twistMin,
                                  float twistMax, float tau);
HavokReferencedObject* hkpRagdollConstraintData_ctor(void* data); // 0x82975740
void hkpRagdollConstraintData_SetInBodySpace(HavokReferencedObject* data, const Vec4* pivotA, const Vec4* pivotB,
                                             const Vec4* planeA, const Vec4* planeB, const Vec4* twistA,
                                             const Vec4* twistB); // 0x82974EB8
void hkpRagdollConstraintData_SetMaxFrictionTorque(HavokReferencedObject* data, float value);         // 0x82975070, Havok: a ragdoll data's +0xF8
// Port-only: a ragdoll data's cone, plane and twist limits, and the tau all three get.
void HavokRagdoll_SetLimits(HavokReferencedObject* data, float coneMax, float planeMin, float planeMax, float twistMin,
                            float twistMax, float tau);

HavokReferencedObject* hkpMalleableConstraintData_ctor(void* data, HavokReferencedObject* inner); // 0x829761C8
void hkpMalleableConstraintData_SetStrength(HavokReferencedObject* data, float value); // 0x82976160, Havok: a malleable data's strength, +0x1C
void* hkpMalleableConstraintData_GetInnerData(void* data); // 0x829761B8, a malleable data's own

HavokReferencedObject* hkpBreakableConstraintData_ctor(void* data, HavokReferencedObject* constraintData); // 0x82976528
void* HavokBreakableData_Inner(void* data); // port-only: a breakable data's own (+0x18)
// Port-only: a breakable constraint data's +0x20, +0x24 and +0x25; its +0x20 alone; and its +0x24 alone.
void HavokBreakableData_SetLimit(HavokReferencedObject* data, float limit, uint8_t removesWhenBroken,
                                 uint8_t revertsVelocity);
void HavokBreakableData_SetLimit(HavokReferencedObject* data, float limit);
void HavokBreakableData_SetRemovesWhenBroken(HavokReferencedObject* data, uint8_t removesWhenBroken);
// Port-only: the runtime byte of a breakable constraint: at its data's +0x1C, in what its +0x28's +0x1C points to.
int8_t HavokBreakableConstraint_RuntimeByte(const HavokReferencedObject* constraint,
                                            const HavokReferencedObject* data);
// Port-only: sets the runtime byte HavokBreakableConstraint_RuntimeByte reads.
void HavokBreakableConstraint_SetRuntimeByte(HavokReferencedObject* constraint, const HavokReferencedObject* data,
                                             int8_t value);

// Constraint motors.

HavokReferencedObject* hkpPositionConstraintMotor_ctor(void* motor, float position); // 0x82972258
HavokReferencedObject* hkpSpringDamperConstraintMotor_ctor(void* motor, float springConstant, float springDamping, float maxForce); // 0x8296D7C0
// Port-only: a new hkpVelocityConstraintMotor with one reference.
void* HavokVelocityMotor_New(float minForce, float maxForce, float tau, float velocity);
// Port-only: a motor's force limits, +0x0C and +0x10, and its floats at +0x14 and +0x18.
void HavokMotor_SetForceLimits(HavokReferencedObject* motor, float minForce, float maxForce);
void HavokMotor_SetStiffnessAndDamping(HavokReferencedObject* motor, float stiffness, float damping);

// Constraint instances.

HavokReferencedObject* hkpConstraintInstance_ctor(void* constraint, void* bodyA, void* bodyB,
                                                  HavokReferencedObject* data, int32_t priority); // 0x829730D8
// The constraint's pivots in each body; 1 for a kind whose pivots it can't give.
int32_t hkpConstraintUtils_GetConstraintPivots(void* constraint, Vec4* pivotA, Vec4* pivotB); // 0x829D3AB0
void* HavokConstraint_Owner(void* constraint); // port-only: a constraint instance's owner (+0x08)
void* HavokConstraint_Data(void* constraint);  // port-only: a constraint instance's data (+0x0C)
void* HavokConstraint_Entity(void* constraint, int32_t index); // port-only: a constraint instance's entities, +0x14 and +0x18
void* HavokConstraintOwner_World(void* owner); // port-only: an hkpConstraintOwner's (island's) world, +0x18
uint8_t HavokConstraint_Priority(const void* constraint); // port-only: a constraint instance's +0x1C
void HavokConstraint_SetWantsRuntime(void* constraint, uint8_t value); // port-only: the byte at +0x1D
// Port-only: a constraint instance's name (+0x20), null for none, and that set.
const char* HavokConstraint_Name(const void* constraint);
void HavokConstraint_SetName(HavokReferencedObject* constraint, const char* name);
// Port-only: sets a constraint instance's user data (+0x24); its results, at +0x1C of its +0x28, null when either is.
void HavokConstraint_SetUserData(HavokReferencedObject* constraint, uint32_t value);
float* HavokConstraint_Results(HavokReferencedObject* constraint);
// Port-only: how a constraint instance weighs its two bodies: its mass changer modifier's (type 0x18) +0x20 and +0x24,
// the modifier added when there's none; and taking that off again.
void HavokConstraint_SetMassFactors(void* constraint, float factorA, float factorB);
void HavokConstraint_ClearMassFactors(void* constraint);

// 0x829DC3D8, hkpMassChangerUtil's constructor: body A's contacts with body B solved as if of those masses.
HavokReferencedObject* hkpMassChangerUtil_ctor(void* changer, void* bodyA, void* bodyB, float massA,
                                                   float massB);
// Port-only: a mass changer's body A (+0x10), and its listener's (+0x0C) vf4 with that body, which lets it go.
void* HavokMassChanger_BodyA(HavokReferencedObject* changer);
void HavokMassChanger_LetGo(HavokReferencedObject* changer, void* body);

// Constraint chains and powered ragdolls.

// hkpConstraintChainInstance, 60 bytes on the Xbox, as the game's own subclass sees it; the native Havok defines
// the members declared here.
class HavokConstraintChainInstance : public HavokObject
{
public:
    explicit HavokConstraintChainInstance(HavokReferencedObject* data); // 0x82971450
    ~HavokConstraintChainInstance() override;                           // 0x829715B8

    physics::ConstraintInstance* instance; // 0x08, port-only: what a world holds for it, made with it
    HavokReferencedObject* chainData;      // 0x0C, the chain data
    void* firstEntity;                     // 0x14, the first entity
    void* secondEntity;                    // 0x18, the second
    HavokArray entities;                   // 0x2C, every entity in order
};
void hkpConstraintChainInstance_addEntity(HavokConstraintChainInstance* chain, void* entity); // 0x82971510
HavokReferencedObject* hkpBallSocketChainData_ctor(void* data);                               // 0x82971780
HavokReferencedObject* hkpStiffSpringChainData_ctor(void* data);                              // 0x82971D18
HavokReferencedObject* hkpPoweredChainData_ctor(void* data);                                  // 0x82972538
void hkpBallSocketChainData_AddPivots(HavokReferencedObject* data, const Vec4* pivotA,
                                      const Vec4* pivotB); // 0x829718F0
void hkpStiffSpringChainData_AddPivotsAndLength(HavokReferencedObject* data, const Vec4* pivotA, const Vec4* pivotB,
                                                float length); // 0x82971E98
void hkpPoweredChainData_AddPivotsAndMotors(HavokReferencedObject* data, const Vec4* pivotA, const Vec4* pivotB,
                                            const Vec4* target, HavokReferencedObject* motorX,
                                            HavokReferencedObject* motorY,
                                            HavokReferencedObject* motorZ); // 0x82972738
// One link of a ball socket chain (32 bytes) and of a powered chain (80 bytes on the Xbox).
struct HavokBallSocketLink
{
    Vec4 pivotA; // 0x00, the pivot in the link's first body
    Vec4 pivotB; // 0x10, and in its second
};
struct HavokPoweredLink
{
    Vec4 pivotA;                      // 0x00, the pivot in the link's first body
    Vec4 pivotB;                      // 0x10, and in its second
    Vec4 targetA;                     // 0x20, its target rotation
    Vec4 targetB;                     // 0x30
    HavokReferencedObject* motors[3]; // 0x40, its motors
    uint8_t switchesTarget;           // 0x4C, whether the target turns the second body instead of the first
};
// Port-only: the links array (+0x18) of a ball socket chain data and of a powered one.
HavokArray* HavokBallSocketChain_Links(HavokReferencedObject* data);
HavokArray* HavokPoweredChain_Links(HavokReferencedObject* data);
// Port-only: the floats at +0x24 and +0x28 of any chain data; a ball socket one's +0x30, a stiff spring one's +0x2C,
// and a powered one's +0x38 and +0x30.
void HavokChainData_SetTauAndDamping(HavokReferencedObject* data, float tau, float damping);
void HavokBallSocketChain_SetMaxErrorDistance(HavokReferencedObject* data, float maxErrorDistance);
void HavokStiffSpringChain_SetCfm(HavokReferencedObject* data, float cfm);
void HavokPoweredChain_SetCfmScales(HavokReferencedObject* data, float angularCfmScale, float linearCfmScale);

// Havok: a powered chain's link, its joint's target rotation and each axis's motor force limits.
void hkpPoweredChainMapper_SetTargetRotation(void* chain, uint32_t link, const Vec4* rotation); // 0x829DC878
void hkpPoweredChainMapper_SetForceLimits(void* chain, uint32_t link, int32_t axis, float minForce,
                                       float maxForce); // 0x829DD710
void hkpPoweredChainMapper_AddConstraintsToWorld(void* world, void* chain);              // 0x829DC628
void hkpPoweredChainMapper_RemoveConstraintsFromWorld(void* world, void* chain); // 0x829DC6C0
const HavokArray* hkpPoweredChainMapper_Chains(const void* mapper); // port-only: a mapper's chains (+0x20)

// Actions.

// hkStepInfo, what an action's applyAction gets.
struct HavokStepInfo
{
    float unk00;
    float unk04;
    float deltaTime;        // 0x08, the step's length
    float inverseDeltaTime; // 0x0C, one over it
};
// hkpUnaryAction, as the game's own subclass sees it; the native Havok defines the members declared here.
// Its Xbox vf3 is applyAction, which the native Havok calls as ApplyAction.
class HavokUnaryAction : public HavokAction
{
public:
    HavokUnaryAction(void* entity, uint32_t userData); // 0x8296C6F0, hkpUnaryAction_ctor
    ~HavokUnaryAction() override;                       // 0x8296C758, hkpUnaryAction_dtor

    int32_t EntityCount() const override { return this->entity ? 1 : 0; }
    void* EntityAt(int32_t) const override { return this->entity; }
    void EntityGone(void* entity) override;

    void* entity; // 0x18, the entity
};
void hkpUnaryAction_SetEntity(HavokUnaryAction* action, void* entity); // 0x8296C668, Havok: moves it onto the entity
// hkpArrayAction, as the game's own subclasses see it; the native Havok defines the members declared here.
// Its Xbox vf3 is applyAction, which the native Havok calls as ApplyAction.
class HavokArrayAction : public HavokAction
{
public:
    explicit HavokArrayAction(uint32_t userData); // inlined on the Xbox
    ~HavokArrayAction() override;                 // 0x8296D588, hkpArrayAction_dtor

    int32_t EntityCount() const override { return entityCount; }
    void* EntityAt(int32_t index) const override { return entities[index]; }
    void EntityGone(void* entity) override;

    void** entities;          // 0x18, the entities
    int32_t entityCount;      // 0x1C, how many
    int32_t capacityAndFlags; // 0x20, the capacity and flags
};
void hkpArrayAction_AddEntity(HavokArrayAction* action, void* entity);    // 0x8296D618
void hkpArrayAction_RemoveEntity(HavokArrayAction* action, void* entity); // 0x8296D3E0
void* HavokAction_World(void* action); // port-only: an hkpAction's world (+0x08)
// Port-only: an hkpAction's vf4 and vf5, which append its entities and phantoms, and its vf7 (Clone).
void HavokAction_Entities(void* action, HavokArray* entities);
void HavokAction_Phantoms(void* action, HavokArray* phantoms);
HavokReferencedObject* HavokAction_Clone(void* action, const HavokArray* entities, const HavokArray* phantoms);
// Port-only: an hkpAction's user data (+0x10) copied to another.
void HavokAction_CopyUserData(HavokUnaryAction* to, const HavokUnaryAction* from);

// Physics systems and datas.

// hkpPhysicsSystem, built on the caller's stack; 0x50 bytes on the Xbox.
struct alignas(16) HavokPhysicsSystem
{
    uint8_t storage[0x80]; // 0x00
};
void hkpPhysicsSystem_ctor(HavokPhysicsSystem* system);                     // 0x82967B80
void hkpPhysicsSystem_dtor(HavokPhysicsSystem* system);                              // 0x82967BE0
void hkpPhysicsSystem_AddRigidBody(HavokPhysicsSystem* system, void* body);     // 0x829680E0, adds the body
// Port-only: the rigid bodies of a physics system (+0x08, count +0x0C).
void* const* HavokPhysicsSystem_RigidBodies(const HavokPhysicsSystem* system, int32_t* count);
// Port-only: an hkpPhysicsSystem's rigid bodies (+0x08), constraints (+0x14), actions (+0x20) and phantoms (+0x2C).
void** HavokPhysicsSystem_Bodies(HavokReferencedObject* system, int32_t* count);
void** HavokPhysicsSystem_Constraints(HavokReferencedObject* system, int32_t* count);
void** HavokPhysicsSystem_Actions(HavokReferencedObject* system, int32_t* count);
void** HavokPhysicsSystem_Phantoms(HavokReferencedObject* system, int32_t* count);
// hkpPhysicsSystem, as the game's own subclass sees it; the native Havok defines the members declared here.
class HavokPhysicsSystemBase : public HavokObject
{
public:
    HavokPhysicsSystemBase();           // 0x82967B80, as hkpPhysicsSystem_ctor
    ~HavokPhysicsSystemBase() override; // 0x82967BE0, hkpPhysicsSystem_dtor

    HavokArray bodies;      // 0x08, its rigid bodies
    HavokArray constraints; // 0x14, constraint instances
    HavokArray actions;     // 0x20, actions
    HavokArray phantoms;    // 0x2C, phantoms
    const char* name;       // 0x38, its name
    void* userData;         // 0x3C, its user data
    bool isActive;       // 0x40, whether it's active
};
// Port-only: an hkpPhysicsData's systems (+0x0C, count +0x10).
HavokReferencedObject** HavokPhysicsData_Systems(const void* data, int32_t* count);

// Breaking parts off, hkpBreakOffPartsUtil.

// What an hkpBreakOffPartsUtil listener hears: the breaking body and its contacts (16 bytes each on the Xbox).
struct HavokBreakOffPoint
{
    void* body;                                           // 0x00, the body touching it
    uint32_t shapeKey;                                    // 0x04, the shape key
    const HavokContactPoint* contactPoint;                // 0x08
    const HavokContactPointProperties* contactProperties; // 0x0C
};
struct HavokBreakOffEvent
{
    void* body;                 // 0x00, the body
    HavokBreakOffPoint* points; // 0x04, an hkArray
    int32_t pointCount;         // 0x08, how many
};
// hkpBreakOffPartsUtil's listener, replaced natively. Its Xbox vf1 is the native Havok's BreakOffSubPart, which gets
// the shape keys to take off the body's shape and the physics system the parts go into.
class HavokBreakOffPartsListener
{
public:
    virtual ~HavokBreakOffPartsListener() = default;
    virtual int32_t BreakOffSubPart(const HavokBreakOffEvent* event, std::vector<uint32_t>* keys,
                                    HavokPhysicsSystem* system) = 0;
};
// 0x829D9608, Havok: builds the 44-byte util over the world that calls the listener.
void* hkpBreakOffPartsUtil_ctor(void* util, void* world, HavokBreakOffPartsListener* listener);
// Has the break-off util watch the body, and break the shape key's part off at that impulse.
void hkpBreakOffPartsUtil_MarkPieceBreakable(void* util, void* body, uint32_t key, float impulse); // 0x829D98B8
// Havok's hkpBreakOffPartsUtil code: the shape keys of an entity whose shape is type 10 or 11.
void hkpBreakOffPartsUtil_DisableShapeKeys(void* entity, const uint32_t* keys, int32_t count);         // 0x829D9B88
// Port-only: the break-off util's listeners (+0x20), an entity's one (+0x8C) and that one's hkpCollisionListener.
HavokArray* HavokBreakOffUtil_Listeners(void* util);
HavokReferencedObject* HavokEntity_BreakOffListener(void* entity);
void HavokEntity_SetBreakOffListener(void* entity, HavokReferencedObject* listener);
void* HavokBreakOffListener_CollisionListener(HavokReferencedObject* listener);

// The world.

// hkpWorldCinfo, built on the caller's stack; 0xD0 bytes on the Xbox, whose offsets the comments give.
struct alignas(16) HavokWorldCinfo
{
    uint8_t unk00[0x10];
    Vec4 gravity;    // 0x10, the gravity
    uint8_t unk20[8];
    uint8_t broadPhaseBorderBehaviour; // 0x28
    uint8_t unk29[7];
    Vec4 boxMin;              // 0x30, a world's lowest corner when its bounds.hasGridBounds is set
    Vec4 boxMax;              // 0x40, and its highest
    float collisionTolerance; // 0x50
    uint8_t unk54[8];
    float maxLinearVelocity;   // 0x5C
    uint8_t unk60[4];
    float minStepTime;   // 0x64
    uint8_t unk68[0x2C];
    float castTolerance;       // 0x94
    int32_t castMaxIterations; // 0x98
    uint8_t unk9C[0xB];
    uint8_t activateOnTransformChange; // 0xA7
    uint8_t unkA8[4];
    float toiResponseRotateNormal;   // 0xAC
    uint8_t unkB0[0xC];
    uint8_t enableDeactivation;      // 0xBC
    uint8_t simulationType;          // 0xBD
    uint8_t enableSimulationIslands; // 0xBE
    uint8_t unkBF;
    int32_t minDesiredIslandSize; // 0xC0
    uint8_t processActionsInSingleThread; // 0xC4
    uint8_t unkC5[0xB];
};
static_assert(sizeof(HavokWorldCinfo) == 0xD0);
void hkpWorldCinfo_ctor(HavokWorldCinfo* info); // 0x829776F0
// 0x82977598, Havok: the solver's iteration count (+0x7C) and the two floats before it, by type 1 to 9.
void hkpWorldCinfo_SetupSolverType(HavokWorldCinfo* info, int32_t type);
void* hkpWorld_ctorWithCinfo(void* world, const HavokWorldCinfo* info, int32_t unk); // 0x82961F50
void hkpAgentRegisterUtil_registerAllAgents(void* dispatcher);                      // 0x829338E0
void* HavokWorld_CollisionDispatcher(void* world); // port-only: an hkpWorld's collision dispatcher (+0x74)
void* HavokWorld_FixedBody(void* world); // port-only: an hkpWorld's fixed body (+0x24)
// Port-only: an hkpWorld's broadphase box, the two Vec4s at +0x2D0, min then max.
const Vec4* HavokWorld_BroadPhaseBox(const void* world);
Vec4 HavokWorld_Gravity(const void* world); // port-only: an hkpWorld's gravity (+0x10)
void hkpWorld_SetGravity(void* world, const Vec4* gravity);                       // 0x8295F148, Havok (hkpWorld, stores it at +0x10)
float hkpWorld_GetCurrentTime(void* world); // 0x8295F158, Havok: the simulation's current time

// Port-only: hkpGroupFilter's constructor, inlined on the Xbox over hkpShapeCollectionFilter_ctor_3 (0x82931468):
// every layer collides with every other.
void* HavokGroupFilter_ctor(void* filter);
int32_t HavokGroupFilter_NewSystemGroup(void* filter); // port-only: adds one to a group filter's +0x30 and gives it
void hkpWorld_SetCollisionFilter(void* world, void* filter, bool unk, int32_t unk2, int32_t unk3); // 0x82966BD8
void hkpWorld_UpdateCollisionFilterOnEntity(void* world, void* entity, int32_t mode, int32_t collectionMode); // 0x82963F80

// What the world holds.
void hkpWorld_AddEntity(void* world, void* entity, int32_t activation);      // 0x8295F708
void hkpWorld_AddEntityBatch(void* world, void** entities, int32_t count, int32_t activation); // 0x82965288
void hkpWorld_RemoveEntity(int32_t* result, void* world, void* entity);                    // 0x8295F8A8
void hkpWorld_RemoveEntityBatch(void* world, void** entities, int32_t count);              // 0x829659A0
void hkpWorld_AddConstraint(void* world, void* constraint);                                // 0x82965DD0
void hkpWorld_RemoveConstraint(int32_t* result, void* world, void* constraint);            // 0x82965F90
void hkpWorld_AddAction(void* world, void* action);                                        // 0x82964470
void hkpWorld_RemoveAction(void* world, void* action);                                     // 0x82966080
void hkpWorld_RemoveActionImmediately(void* world, void* action);                          // 0x82964660
void hkpWorld_DetachActionFromEntity(void* world, void* action, void* entity); // 0x829648B8
void hkpWorld_AddPhantom(void* world, void* phantom);                                      // 0x82960EA8
void hkpWorld_AddPhantomBatch(void* world, void** phantoms, int32_t count);                // 0x829660D8
void hkpWorld_RemovePhantom(void* world, void* phantom);                                   // 0x8295F9D8
void hkpWorld_RemovePhantomBatch(void* world, void** phantoms, int32_t count);             // 0x82966488
void hkpWorld_AddPhysicsSystem(void* world, HavokPhysicsSystem* system);             // 0x82966790
void hkpWorld_AddCollisionListener(void* world, HavokCollisionListener* listener); // 0x82961430, Havok: adds it
void hkpWorld_RemoveCollisionListener(void* world, HavokCollisionListener* listener); // 0x8295FDD8, Havok: removes it

// The world's queries.
void hkpWorld_CastRay(void* world, const HavokRayCastInput* input, HavokRayHitCollector* collector); // 0x8295F3F8
// 0x82963190, the linear cast; start gets the hits already touching at from.
void hkpWorld_LinearCast(void* world, const HavokCollidable* collidable, const HavokLinearCastInput* input,
                               HavokCdPointCollector* collector, HavokCdPointCollector* start);
// 0x82964C28 and 0x82964A08, the overlap queries; the Xbox also passes the world's collision input (+0x6C).
void hkpWorld__getPenetrations(void* world, const HavokCollidable* collidable, HavokCdBodyPairCollector* collector);
void hkpWorld__getClosestPoints(void* world, const HavokCollidable* collidable, HavokCdPointCollector* collector);
// Port-only: the world's dispatcher's getClosestPoints between the collidable and the entity's own.
void HavokWorld_GetClosestPoints(void* world, const struct HavokCollidable* collidable, void* entity,
                                 class HavokCdPointCollector* collector);

// The world's step, with "TtWatchDog:FreeMem" monitor timers.
void hkpWorld_SetFrameTimeMarker(void* world, float frameTime);         // 0x8295F1A8, Havok
bool hkpWorld_IsSimulationAtMarker(void* world);                 // 0x8295F1B0, Havok
void hkpWorld_SetStepLength(void* world, float step);     // 0x8295F1C0, Havok
void hkpWorld_StepProcessMt(void* world, const int32_t* threadIndex);        // 0x8295F1C8
void hkpWorld_AdvanceTime(void* world);                       // 0x8295FFA8, Havok
void hkpWorld_FinishMtStep(void* world);                       // 0x829600A0, Havok
void hkpWorld_SplitAllMarkedIslands(void* world);                            // 0x8297D8D0
void HavokWorld_TidyBroadPhase(void* world); // port-only: vf12 of the hkpWorld's +0x54 object

// What a TOI resource manager fills in: five counts and the solver's scratch memory.
struct HavokToiResources
{
    int32_t unk00;
    int32_t unk04;       // 0x04
    int32_t unk08;       // 0x08
    int32_t unk0C;       // 0x0C
    int32_t unk10;       // 0x10
    int32_t unk14;       // 0x14
    void* scratch;       // 0x18, the scratch memory
    int32_t scratchSize; // 0x1C, its size
};
// hkpToiResourceMgr, as the game's own subclass sees it; the native Havok defines the members declared here. Its Xbox
// vf1 and vf3 to vf6 are the native Havok's CalcStatistics, BeginToiAndSetupResources, Vf4, Vf5 and EndToi.
class HavokToiResourceMgr : public HavokObject
{
public:
    virtual void CalcStatistics(HavokStatisticsCollector* collector) = 0;
    virtual int32_t BeginToiAndSetupResources(const void* event, const void* otherEvents, HavokToiResources* out) = 0;
    virtual int32_t Vf4() = 0;
    virtual int32_t Vf5() = 0;
    virtual void EndToi(const void* event, const void* otherEvents, const HavokToiResources* resources) = 0;
};
// Port-only: an hkpWorld's simulation's (+0x08) TOI resource manager (+0x3C).
HavokToiResourceMgr** HavokWorld_ToiResourceMgr(void* world);

// hkpBroadPhaseBorder, as the game's own subclass sees it; the native Havok defines the members declared here.
// Its Xbox vf3 is maxPositionExceededCallback, which the native Havok calls as MaxPositionExceeded.
class HavokBroadPhaseBorder : public HavokObject
{
public:
    HavokBroadPhaseBorder(void* world, int32_t type); // 0x82979898, hkpBroadPhaseBorder_ctor
    ~HavokBroadPhaseBorder() override;                 // 0x82979690, hkpBroadPhaseBorder_dtor
    virtual void MaxPositionExceeded(void* entity) = 0;

    physics::World* watchedWorld; // 0x10, the world it watches
};
void hkpWorld_SetBroadPhaseBorder(void* world, HavokBroadPhaseBorder* border); // 0x8295F340, Havok: sets it

// The vehicle kit; the game derives its vehicle and its parts from these.

class HavokVehiclePart : public HavokObject // the base of hkpVehicleData and the hkpVehicle* parts
{
};
// A wheel's parameters in hkpVehicleData, 40 bytes on the Xbox.
struct HavokVehicleWheelParams
{
    float radius;                // 0x00, the radius
    float mass;                  // 0x04, the mass
    float width;                 // 0x08, the width
    float friction;              // 0x0C, the friction
    float viscosity;             // 0x10, the viscosity
    float maxFriction;           // 0x14, the most friction
    float slipFactor;            // 0x18, scales the chassis' speed into the axle's slip
    float groundPushShare;       // 0x1C, how much of its suspension's push the ground gets back
    float maxGroundAcceleration; // 0x20, the most of that, over the ground's mass and the step
    int8_t axle;                 // 0x24, its axle
    uint8_t unk25[3];
};
// hkpVehicleData, 416 bytes on the Xbox; offsets in comments are its.
class HavokVehicleData : public HavokVehiclePart
{
public:
    HavokVehicleData(); // 0x829E5748, hkpVehicleData_ctor
    ~HavokVehicleData() override = default;

    uint8_t unk08[8];
    Vec4 gravity;      // 0x10
    int8_t wheelCount; // 0x20, the wheels
    uint8_t unk21[0xF];
    Vec4 up;                          // 0x30, up in the chassis' space
    Vec4 forward;                     // 0x40, forward
    Vec4 spinAxis;                    // 0x50, the wheels' spin axis
    float torqueRollFactor;           // 0x60
    float torquePitchFactor;          // 0x64
    float torqueYawFactor;            // 0x68
    float extraTorqueFactor;          // 0x6C, how much the steering turns the chassis
    float maxPositionalFrictionSpeed; // 0x70
    float chassisInertiaYaw;          // 0x74
    float chassisInertiaRoll;         // 0x78
    float chassisInertiaPitch;        // 0x7C
    float frictionEqualizer;          // 0x80
    float normalClipCos;              // 0x84, a contact normal steeper from the suspension than this cosine is clipped
    float maxSolverMassRatio;         // 0x88, how much heavier than the chassis a ground body counts for at most
    HavokArray wheelParams; // 0x8C, HavokVehicleWheelParams
    HavokArray axleWheels;  // 0x98, each axle's wheels, int8_t
    uint8_t frictionDescription[0xDC]; // 0xA4, the friction solver's description, which hkpVehicleFriction_InitDescription fills
    Vec4 inverseInertiaScale;          // 0x180, the inertia's scale; w is the inverse mass
};
// 0x8295B1D0, Havok: fills the friction solver's description from the cinfo the game builds.
void hkpVehicleFriction_InitDescription(const void* cinfo, void* description);
// 0x829E97E0, Havok: the primary transmission ratio that reaches the top speed at the top rpm in the top gear.
float Vehicle_CalculatePrimaryGearRatio(float topSpeed, float wheelRadius, float maxRpm, float topGearRatio);
// hkpVehicleInstance::WheelInfo, 192 bytes on the Xbox.
struct HavokVehicleWheelInfo
{
    Vec4 contactPoint;        // 0x00, the contact point
    Vec4 contactNormal;       // 0x10, its normal; w is the distance
    float contactFriction;    // 0x20, the friction there
    void* contactBody;        // 0x24, the body touched, null for none
    uint32_t contactShapeKey; // 0x28, its shape key
    uint8_t unk2C[4];
    Vec4 hardpoint;         // 0x30, the hardpoint in the world
    Vec4 rayEnd;            // 0x40, the suspension ray's end in the world
    float suspensionLength; // 0x50, the suspension's length
    uint8_t unk54[0xC];
    Vec4 suspensionDirection; // 0x60, the suspension's direction in the world
    Vec4 localSpinAxis;       // 0x70, the spin axis in the chassis' space
    Vec4 spinAxis;            // 0x80, and in the world
    Vec4 steeringRotation;    // 0x90, the steering's rotation
    float spinVelocity;       // 0xA0, the spin velocity
    float spinAngle;          // 0xA4, the spin angle
    float skidEnergy;         // 0xA8
    float sideForce;          // 0xAC
    float forwardSlip;        // 0xB0
    float sideSlip;           // 0xB4
    uint8_t unkB8[8];
};
// hkVelocityAccumulator, 0x80 bytes on the Xbox.
struct HavokVelocityAccumulator
{
    uint8_t type;       // 0x00, its type
    uint8_t isIdentity; // 0x01, set when rotation is the identity
    uint8_t unk02[2];
    uint32_t deactivationClass; // 0x04
    uint8_t unk08[8];
    Vec4 linearVelocity;        // 0x10, the linear velocity
    Vec4 angularVelocity;       // 0x20, the angular velocity in rotation's space
    Vec4 inverseInertiaAndMass; // 0x30, the inverse inertia's scale; w is the inverse mass
    Vec4 centreOfMass;          // 0x40
    Vec4 rotation[3];           // 0x50, the columns of the rotation from the world into its space
};
// 0x8296FBA0, Havok: the accumulators for count motions at the step.
void HavokMotions_BuildVelocityAccumulators(const HavokStepInfo* step, void* const* motions, int32_t count, int32_t motionOffset,
                          HavokVelocityAccumulator* out);
// 0x8295B630, Havok: the vehicle friction solver; step is the step's length and one over it.
void hkpVehicleFriction_Solve(const float* step, const void* description, void* axles, void* status);
// hkpVehicleInstance, as the game's own vehicle sees it; the native Havok defines the members declared here.
class HavokVehicleInstance : public HavokUnaryAction
{
public:
    explicit HavokVehicleInstance(void* chassis); // 0x829E6170, hkpVehicleInstance_ctor
    ~HavokVehicleInstance() override;             // 0x829E6268
    virtual void Init();                          // 0x829E6610
    virtual float CalcMPH();                         // 0x829E6120: the chassis' speed in mph
    // 0x829E5DF0: the accumulator of a body that doesn't move.
    virtual void HandleFixedGroundAccum(void* body, HavokVelocityAccumulator* accumulator);

    HavokVehicleData* vehicleData;               // 0x1C
    class VehicleDriverInput* driverInput; // 0x20
    class VehicleSteering* steering; // 0x24
    class VehicleCarEngine* engine;     // 0x28
    class VehicleTransmission* transmission; // 0x2C
    class VehicleBrake* brake;     // 0x30
    class VehicleSuspension* suspension; // 0x34
    class VehicleAerodynamics* aerodynamics; // 0x38
    class VehicleWheelCollide* wheelCollide; // 0x3C
    uint8_t tyreMarks[4];
    class VehicleVelocityDamper* velocityDamper; // 0x44
    HavokArray wheelInfos;    // 0x48, HavokVehicleWheelInfo
    float frictionStatus[18]; // 0x54, the friction solver's status, two axles of nine floats
    class VehicleInputStatus* inputStatus; // 0x9C
    HavokArray fixedWheels;    // 0xA0, each wheel's fixed flag, bytes
    float timeSinceMaxPedal;   // 0xAC, what the brake keeps between steps
    uint8_t isTryingToReverse; // 0xB0, set while reversing
    uint8_t unkB1[3];
    float torque;                   // 0xB4, the engine's torque
    float rpm;                      // 0xB8, its rpm
    float mainSteeringAngle;        // 0xBC, the main steering angle
    HavokArray wheelSteeringAngles; // 0xC0, each wheel's steering angle, floats
    uint8_t isReversing;            // 0xCC, the transmission's reversing flag
    int8_t gear;                    // 0xCD, its gear
    uint8_t isDelayed;              // 0xCE
    uint8_t unkCF;
    float clutchDelayLeft;       // 0xD0
};
// 0x829E5E68, Havok: each wheel's hardpoint, suspension direction and ray end in the world.
void HavokVehicleInstance_PlaceWheelRays(HavokVehicleInstance* instance, const Matrix44* transform);
// 0x829E5D00, Havok: a new wheel info.
void HavokVehicleWheelInfo_Init(HavokVehicleWheelInfo* info);
