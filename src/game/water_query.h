#pragma once

#include <cstddef>
#include <cstdint>

#include "core/inline_array.h"
#include "core/math.h"

struct GameWorld;
class RigidBodyProbe;

// A face of a ProbeShape shape, 32 bytes.
struct ProbeShapeFace
{
    int32_t pointCount;      // 0x00, its point count, 3 or 4
    uint8_t pointIndices[8]; // 0x04, its points
    float area;              // 0x0C
    Vec4 normal;             // 0x10, its normal
};

// The third list of a ProbeShape shape, 32 bytes.
struct ProbeShapeSphere
{
    Vec4 centre;          // 0x00, a point
    float radius;         // 0x10
    float volumeFraction; // 0x14
    uint8_t unk18[8];
};

// One of the 11 shapes at 0x82D9F9A0 that VehicleBodyProbe::AddShape builds its entries from, 688 bytes.
struct ProbeShape
{
    int32_t pointCount;          // 0x00, the point count
    int32_t faceCount;           // 0x04, the face count
    int32_t sphereCount;         // 0x08, the spheres count
    float volume;                // 0x0C
    Vec4 points[8];              // 0x10, the points
    ProbeShapeFace faces[8];     // 0x90
    ProbeShapeSphere spheres[9]; // 0x190
};
static_assert(sizeof(ProbeShape) == 0x2B0);

// Filled by static initializers 0x82CEDC68 to 0x82CEEFC8, one per shape.
extern const ProbeShape kProbeShapes[11];

const ProbeShape* ProbeShape_Get(uint32_t kind); // 0x8234E620, kinds 1 to 10, else shape 0
int32_t ProbeShape_GetFaceCount(uint32_t kind);           // 0x8234E6D0, the shape's face count
float ProbeShape_GetVolume(uint32_t kind);      // 0x8234E788, the shape's volume

// What VehicleBodyProbe::AddShape reads per face of the shape, 48 bytes.
struct ProbeFaceParams
{
    uint32_t flags; // 0x00, flag 0x40 is copied to the face
    float unk04;           // 0x04
    float areaScale;       // 0x08, times the shape face's area
    float dragCoefficient; // 0x0C
    Vec4 airLift;          // 0x10, turned with the entry; w is kept
    Vec4 waterLift;        // 0x20, likewise
};

// A face of a RigidBodyProbeEntry, 64 bytes.
struct ProbeFace
{
    uint16_t flags;      // 0x00, 1 to 0x20 by its normal's signs, 0x40 from the params, 0x80 with no neighbour face
    uint16_t pointCount; // 0x02, its point count
    uint8_t pointIndices[4]; // 0x04, its points
    float area;            // 0x08
    float dragCoefficient; // 0x0C
    Vec4 normal;           // 0x10, its normal
    Vec4 airLift;          // 0x20
    Vec4 waterLift;        // 0x30
};

// An entry of a RigidBodyProbeEntry's spheres, 112 bytes: a sphere the water lifts.
struct ProbeSphere
{
    Vec4 centre;          // 0x00, the shape's sphere's, turned and moved with the entry
    float radius;         // 0x10, the shape's sphere's
    float volumeFraction; // 0x14, likewise
    float unk18;          // 0x18
    uint8_t unk1C[4];
    float underwaterVolume; // 0x20, how much of it is under water
    float unk24;            // 0x24
    float waterHeight;      // 0x28, the water height; the first point's is used for all
    float waterDensity;     // 0x2C, the probe's waterCallback's waterDensity
    Vec4 waterPlane;        // 0x30, the water plane
    Vec4 waterPush;         // 0x40, the water's push
    Vec4 worldCentre;       // 0x50, centre moved by the body
    Vec4 underwaterCentre;  // 0x60, the centre of what's under water
};

// Where a face meets a neighbour entry's face, 8 bytes; 0xFFFF when it meets none.
struct ProbeFaceLink
{
    uint16_t neighbour;     // 0x00, the neighbour entry
    uint16_t neighbourFace; // 0x02, its face
    float sharedArea;       // 0x04, the smaller of the two faces' areas
};

// An entry of a VehicleBodyProbe's shapeEntries, 1376 bytes.
struct RigidBodyProbeEntry
{
    uint8_t unk00;          // entries with 2 are left out of the openFaceAreas sums
    uint8_t shapeKind;      // 0x01, the shape kind
    int16_t id;             // 0x02
    float mass;             // 0x04, the shape's volume times the add's first float
    float volume;           // 0x08, the shape's
    float underwaterWeight; // 0x0C
    Vec4 position;          // 0x10, its position
    Vec4 pointsCentre;      // 0x20, the centre of its turned points
    Vec4 radii;             // 0x30
    uint8_t pointCount;     // 0x40, the point count
    int8_t faceCount;       // 0x41, the face count
    int8_t openFaceCount;   // 0x42, how many faces meet no neighbour face
    uint8_t unk43;
    int8_t sphereCount;      // 0x44, the spheres count
    uint8_t flags;           // 0x45, flags
    uint16_t doneFlags;      // 0x46, worked out this step: 1 worldPosition, 2 worldPoints, 4 worldCentre, 0x80 water
    uint16_t waterFlags;     // 0x48, 1 in water, 2 only partly, 4 a face drags, 8 its faces were tried
    uint16_t lastWaterFlags; // 0x4A
    uint8_t gridCell[3]; // 0x4C, its cell in the pointsCentre grid
    uint8_t unk4F;
    Vec4 turnedPoints[8];   // 0x50, its points, turned
    ProbeFace faces[6];     // 0xD0
    ProbeSphere spheres[5]; // 0x250
    ProbeFaceLink links[6]; // 0x480
    float unk4B0;           // 0x4B0
    uint32_t groupBit;      // 0x4B4, 1 shifted by the add's shift; matched against groupMask
    uint8_t unk4B8[8];
    Vec4 worldPosition;  // 0x4C0, position moved by the body
    Vec4 worldCentre;    // 0x4D0, position plus pointsCentre moved by the body
    Vec4 worldPoints[8]; // 0x4E0, turnedPoints plus position moved by the body
};
static_assert(sizeof(RigidBodyProbeEntry) == 0x560);

// What a RigidBodyProbe's listeners hold; its GatherForces and OnForcesApplied call these.
class RigidBodyProbeListener
{
public:
    virtual void AdjustForces(void* body, const Matrix44* transform, RigidBodyProbe* probe, float deltaTime) = 0;
    virtual void OnForcesApplied(void* body, RigidBodyProbe* probe, float deltaTime) = 0;
};

// What VehicleBodyProbe::GatherForces fills from its five lists, 64 bytes on the Xbox.
struct ProbeForceLists
{
    struct
    {
        uint32_t count;
        void* data;
    } lists[5];        // 0x00, contacts to otherImpulses
    int32_t dampsSpin; // 0x28, the probe's while g_probeSpinDampingEnabled is set
    Vec4 spinScale;    // 0x30, the probe's
};

// An entry of the probe's lists 1 to 4, 48 bytes; the RigidBodyPhysics action applies them.
struct ProbeImpulse
{
    int32_t id;     // 0x00, an id
    float length;   // 0x04, impulse's length
    uint32_t flags; // 0x08, flags: 2 an angular impulse, else 1 a linear one, else one at point
    uint8_t unk0C[4];
    Vec4 point;   // 0x10, the point
    Vec4 impulse; // 0x20, the impulse; per second unless flag 2
};

// An entry of a VehicleBodyProbe's contacts, 128 bytes: a face of an entry the water drags on.
struct ProbeContact
{
    uint32_t id;           // 0x00, the entry's id, with the face index in the high half
    float dragCoefficient; // 0x04, the face's
    uint8_t unk08[0x18];
    Vec4 centre;            // 0x20, the face's centre
    Vec4 normal;            // 0x30, the face's normal
    float dryArea;          // 0x40, the face's area above water
    float airDensity;       // 0x44, the probe's airCallback's value
    float airSpeed;         // 0x48, the face's speed along its normal
    float airLiftDivisor;   // 0x4C, the face's airLift.w
    Vec4 airLift;           // 0x50, the face's, turned
    float wetArea;          // 0x60, the face's area under water
    float waterDensity;     // 0x64, the first sphere's
    float waterSpeed;       // 0x68, as airSpeed
    float waterLiftDivisor; // 0x6C, the face's waterLift.w
    Vec4 waterLift;         // 0x70, the face's, turned
};
static_assert(sizeof(ProbeContact) == 0x80);

// The world is the probe's ownerWorld, the body what GatherForces got.
using ProbeAirCallback = void (*)(GameWorld* world, void* body, const Vec4* point, float radius,
                                          float* value, Vec4* out);
using ProbeWaterCallback = void (*)(GameWorld* world, void* body, const Vec4* point, float* height,
                                          float* waterDensity, Vec4* plane, Vec4* push);

// Base vtable 0x82115E60; BoxBodyProbe, VehicleBodyProbe and SphereBodyProbe derive from it. The RigidBodyPhysics
// action (vtable 0x82115900) runs GatherForces and OnForcesApplied on its body each step.
class RigidBodyProbe
{
public:
    RigidBodyProbe();          // 0x8234AE60
    virtual ~RigidBodyProbe(); // 0x8234AFA0
    virtual void GatherForces(void* body, const Matrix44* transform, const Vec4* gravity, float deltaTime, uint8_t flags,
                     ProbeForceLists* out) = 0;
    virtual void OnForcesApplied(void* body, float deltaTime) = 0;
    virtual int32_t AddShape(uint8_t unk, int16_t unk2, uint32_t kind, int32_t shift, const Vec4* position,
                        const Matrix44* rotation, float unk3, float unk4, float unk5,
                        const ProbeFaceParams* faces, int32_t unk6); // 0x826B9BC8
    // Adds one entry of size, turned by rotation and centred on centre; 0 when it can't.
    virtual int32_t AddSizedShape(int16_t id, int32_t shift, const Matrix44* rotation, float density, float unk, float unk2,
                        uint32_t flags, const ProbeFaceParams* faces, const Vec4& size,
                        const Vec4& centre); // 0x826B9BC8
    virtual int32_t LinkFaces() = 0;
    virtual void Reset();                         // 0x8234C710
    virtual InlineArray* GetImpulseList(uint32_t which) = 0;

    static void* operator new(size_t size) noexcept;
    static void operator delete(void* block);

    uint8_t unk04[0xC];
    GameWorld* ownerWorld; // 0x10, the world the callbacks get; Entity_StartProbe sets it
    Vec4 gridMin;                // 0x20, the entries' low corner, less half a unit
    Vec4 gridMax;                // 0x30, their high corner, plus half a unit
    int32_t waterFlags;          // 0x40, the entries' together
    int32_t usesFirstSphereOnly; // 0x44
    int32_t isEnabled;           // 0x48
    int32_t unk4C;               // 0x4C
    int32_t ignoresWaterPush;    // 0x50
    ProbeAirCallback airCallback;     // 0x54, RigidBodyProbe_DefaultGetAir until set
    ProbeWaterCallback waterCallback; // 0x58, RigidBodyProbe_DefaultGetWaterHeight until set
    float airDensity;   // 0x5C
    float waterDensity; // 0x60
    Vec4 unk70;         // 0x70
    InlineArray shapeEntries; // 0x80, RigidBodyProbeEntry entries in VehicleBodyProbe
    int32_t listenerCount;    // 0x94, the listeners count
    RigidBodyProbeListener* listeners[16]; // 0x98, Vehicle_AddProbeListener adds at most 16
    uint8_t unkD8[8];
    Vec4 spinScale;                 // 0xE0
    int32_t dampsSpin;              // 0xF0
    float totalVolume;              // 0xF4, the entries' volumes added up
    float underwaterVolume;         // 0xF8
    float weightedUnderwaterVolume; // 0xFC
    float unk100;                   // 0x100
    float unk104;                   // 0x104
    Vec4 unk110;                    // 0x110
    int32_t nextGroup;              // 0x120
    uint32_t groupMask;     // 0x124, the entries' groupBits the openFaceAreas sums take
    float openFaceAreas[6]; // 0x128, per direction 1 to 0x20, the faces with no neighbour
    uint8_t waterFlagsById[0x100]; // 0x140, by the low byte of an entry's id, its waterFlags together
};

// vtable 0x82115EA0, 688 bytes on the Xbox; a vehicle's probe.
class VehicleBodyProbe : public RigidBodyProbe
{
public:
    VehicleBodyProbe(uint32_t entries, uint32_t capacity, uint32_t capacity2); // 0x8234D730
    ~VehicleBodyProbe() override;                                               // 0x8234D7E8
    void GatherForces(void* body, const Matrix44* transform, const Vec4* gravity, float deltaTime, uint8_t flags,
             ProbeForceLists* out) override;        // 0x8234D870
    void OnForcesApplied(void* body, float deltaTime) override; // 0x8234DBC8
    int32_t AddShape(uint8_t unk, int16_t id, uint32_t kind, int32_t shift, const Vec4* position,
                const Matrix44* rotation, float density, float underwaterWeight, float unk5, const ProbeFaceParams* faces,
                int32_t queriesEveryStep) override; // 0x8234DC48
    int32_t LinkFaces() override;                         // 0x8234DFE0
    InlineArray* GetImpulseList(uint32_t which) override;      // 0x8234E5E0

    InlineArray contacts;         // 0x240, 128-byte entries
    InlineArray buoyancyImpulses; // 0x254, 48-byte entries
    InlineArray dragImpulses;     // 0x268, 48-byte entries
    InlineArray liftImpulses;     // 0x27C, 48-byte entries
    InlineArray otherImpulses;    // 0x290, 48-byte entries
    int32_t nextEntryFlags;       // 0x2A4, its low byte goes into each entry's flags; bit 2 flips with each add
};

// vtable 0x82115E80, 688 bytes on the Xbox: one box entry, lifted by five spheres; Entity_MakeProbe makes it.
class BoxBodyProbe : public RigidBodyProbe
{
public:
    BoxBodyProbe();           // 0x8234C9B0
    ~BoxBodyProbe() override; // 0x8234CA80
    void GatherForces(void* body, const Matrix44* transform, const Vec4* gravity, float deltaTime, uint8_t flags,
             ProbeForceLists* out) override;        // 0x8234CB10
    void OnForcesApplied(void* body, float deltaTime) override; // 0x824E3AD0, does nothing
    int32_t AddSizedShape(int16_t id, int32_t shift, const Matrix44* rotation, float density, float underwaterWeight, float unk2,
                uint32_t flags, const ProbeFaceParams* faces, const Vec4& size,
                const Vec4& centre) override; // 0x8234CE38
    int32_t LinkFaces() override;                   // 0x826B9BD0
    InlineArray* GetImpulseList(uint32_t which) override; // 0x8234E5E0, as VehicleBodyProbe's

    InlineArray contacts;         // 0x240, 128-byte entries
    InlineArray buoyancyImpulses; // 0x254, 48-byte entries
    InlineArray dragImpulses;     // 0x268, 48-byte entries
    InlineArray liftImpulses;     // 0x27C, 48-byte entries
    InlineArray otherImpulses;    // 0x290, 48-byte entries
    float verticalDamping;        // 0x2A4, how hard the water damps the vertical speed
    float underwaterSpinScale;    // 0x2A8, spinScale's scale when fully under water
};

// vtable 0x82115EC0, 672 bytes on the Xbox: one sphere entry; Entity_MakeProbe makes it.
class SphereBodyProbe : public RigidBodyProbe
{
public:
    SphereBodyProbe();           // 0x8234E840
    ~SphereBodyProbe() override; // 0x8234E8F8
    void GatherForces(void* body, const Matrix44* transform, const Vec4* gravity, float deltaTime, uint8_t flags,
             ProbeForceLists* out) override;        // 0x8234E980
    void OnForcesApplied(void* body, float deltaTime) override; // 0x824E3AD0, does nothing
    int32_t AddSizedShape(int16_t id, int32_t shift, const Matrix44* rotation, float density, float underwaterWeight, float unk2,
                uint32_t flags, const ProbeFaceParams* faces, const Vec4& size,
                const Vec4& centre) override; // 0x8234F240
    int32_t LinkFaces() override;                   // 0x826B9BD0
    InlineArray* GetImpulseList(uint32_t which) override; // 0x8234F580

    InlineArray buoyancyImpulses; // 0x240, 48-byte entries
    InlineArray dragImpulses;     // 0x254, 48-byte entries
    InlineArray liftImpulses;     // 0x268, 48-byte entries
    InlineArray otherImpulses;    // 0x27C, 48-byte entries
    float verticalDamping;        // 0x290, as BoxBodyProbe's
    float underwaterSpinScale;    // 0x294, likewise
};

// These add an angular impulse entry to list 3, or a linear one to list which; 0 when there's no room.
int32_t RigidBodyProbe_AddAngularImpulse(RigidBodyProbe* probe, int32_t id, const Vec4* impulse);            // 0x8234C4F8
int32_t RigidBodyProbe_AddLinearImpulse(RigidBodyProbe* probe, uint32_t which, int32_t id, const Vec4* impulse);   // 0x8234C430
// Adds an impulse entry at point to list; 0 when there's no room.
int32_t ProbeImpulse_AddToList(InlineArray* list, int32_t id, const Vec4* point, const Vec4* impulse,
                           uint32_t flags); // 0x8234BE68

// GatherForces' steps over a probe's RigidBodyProbeEntry list: where its points sit in the water, the lift on them,
// the faces the water drags on and the drag.
void RigidBodyProbe_QueryEntryWater(RigidBodyProbe* probe, RigidBodyProbeEntry* entry, const Matrix44* transform,
                                 void* body); // 0x8234C258
void RigidBodyProbe_MeasureUnderwater(RigidBodyProbe* probe, const Matrix44* transform, InlineArray* entries, void* body,
                                 int32_t useEntryCentre); // 0x8234B730
void RigidBodyProbe_AddBuoyancyImpulses(InlineArray* entries, InlineArray* out, const Vec4* gravity); // 0x8234BA90
void RigidBodyProbe_PlaceDraggedEntries(RigidBodyProbe* probe, void* body, const Matrix44* transform,
                               InlineArray* entries); // 0x8234B000
void RigidBodyProbe_CollectDragContacts(RigidBodyProbe* probe, void* body, const Matrix44* transform, InlineArray* entries,
                        InlineArray* out); // 0x8234B198
void RigidBodyProbe_AddDragAndLiftImpulses(RigidBodyProbe* probe, InlineArray* in, InlineArray* out,
                                 InlineArray* out2); // 0x8234BB28
// The sum of list 0's linear impulses into out; returns its length.
float RigidBodyProbe_GetBuoyancy(RigidBodyProbe* probe, Vec4* out); // 0x8234C5C0
// Scales a list's impulses.
void ProbeImpulse_ScaleList(InlineArray* list, float scale); // 0x8234C6A0

void RigidBodyProbe_DefaultGetAir(GameWorld* world, void* body, const Vec4* point, float radius, float* value,
                     Vec4* out); // 0x8234C800
void RigidBodyProbe_DefaultGetWaterHeight(GameWorld* world, void* body, const Vec4* point, float* height,
                                         float* density, Vec4* plane, Vec4* push); // 0x8234C890

// Settings the classes read; the credits scene also uses g_probeLiftEnabled.
extern int32_t g_probeDragEnabled;
extern int32_t g_probeLiftEnabled;
extern int32_t g_probeBuoyancyEnabled;
extern int32_t g_probeDragForced;
extern int32_t g_probeLiftForced;
extern int32_t g_probeBuoyancyForced;
extern int32_t g_probeListenersEnabled;
extern int32_t g_probeSpinDampingEnabled;
extern float g_probeDragScale;
extern float g_airDensity;
extern float g_airDensityFalloff;
extern float g_waterDensity;
