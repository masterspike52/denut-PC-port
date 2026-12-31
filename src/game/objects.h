#pragma once

#include <cstdint>

#include "core/asset_id.h"
#include "core/math.h"

#include <set>

class MultiplayerObject;
struct ObjCreateParams;
struct ObjectClass;
struct MultiplayerSession;

// An object Object_Create makes; past this header its layout depends on its class.
struct Object
{
    const ObjectClass* objectClass; // 0x00, its class
    int32_t type; // 0x04, its type
    int32_t tag;  // 0x08, its object tag, from the params' tagName
    uint32_t assetId;  // 0x0C, Object_Create clears it; obj_Init gives it the params' asset
    uint32_t typeBits; // 0x10, LevelElementPlayerSpawn_Run gives it its element's
    uint32_t unk14;    // 0x14, cleared by obj_Init
    uint8_t unk18[4];
    int32_t isNetworked;          // 0x1C, Object_DestroyAndFree only unlinks netObject and g_networkedObjects while set
    MultiplayerObject* netObject; // 0x20, its net object
    int32_t isLocal;              // 0x24, set while it's local
    int32_t countsInRun;          // 0x28, set while it counts in g_deferredRunObjectCounts
    uint32_t runNumber;           // 0x2C, the run number it counts under
};

// The sizes a class's first step gives: the object's, then the params' its init takes.
struct ObjectSizes
{
    uint32_t objectSize; // 0x00
    uint32_t paramsSize; // 0x04
};
using ObjectSizeStep = void (*)(ObjectSizes* sizes);
using ObjectInitStep = int32_t (*)(Object* object, const ObjCreateParams* params); // 0 when it fails
using ObjectDestroyStep = void (*)(Object* object);

// What a type's class getter returns; obj's (0x8236A360) holds obj_GetSize, obj_Init, obj_Destroy and DoNothing.
struct ObjectClass
{
    ObjectSizeStep getSize;    // 0x00
    ObjectInitStep init;       // 0x04, its init step
    ObjectDestroyStep destroy; // 0x08, its destroy step, obj_Destroy for obj
    void (*handleMessage)(Object* object, void* message);             // 0x0C, handles a message
    MultiplayerObject* (*createNetObject)(MultiplayerSession* party); // 0x10, makes the type's net object
};

// The class steps that do nothing (0x824E3AD0), whatever a slot takes.
template <typename... Args>
void ObjectClass_DoNothing(Args...)
{
}

// The ones that only return 1 (0x826B9BD0), an init step's among them.
template <typename... Args>
int32_t ObjectClass_ReturnOne(Args...)
{
    return 1;
}

extern std::set<Object*> g_networkedObjects; // the objects Object_DestroyAndFree erases while isNetworked is set

// Port-only: runs the class getter at that Xbox address (ObjectTypeRecord::getterAddress); null for one not ported yet.
const ObjectClass* ObjectClass_FromGetter(uint32_t getter);

void obj_GetSize(ObjectSizes* sizes);                              // 0x8236A348
int32_t obj_Init(Object* object, const ObjCreateParams* params);    // 0x822645D0
void obj_Destroy(Object* object);                                  // 0x821BFBA8
const ObjectClass* Obj_GetClass();                                 // 0x8236A360

// entityUiMainMenu's class: 12 slots, none of which do anything.
struct EntityUiClass : ObjectClass
{
    void (*steps[7])(Object* object); // 0x14
};
void entityUiMainMenu_GetSize(ObjectSizes* sizes); // 0x824970F8
const ObjectClass* EntityUiMainMenu_GetClass();    // 0x82497110

const ObjectClass* ObjectType_Class(int32_t type); // 0x82245958
void Object_RunDestroyChain(Object* object, int32_t type, ObjectDestroyStep previous); // 0x8236A828
bool Object_IsNetworked(Object* object);  // 0x821EDD50
void Object_DestroyAndFree(void* object); // 0x822459C0
// Makes an object of the type from the params, its net object given when it comes from the network.
Object* Object_Create(int32_t type, const ObjCreateParams* params, MultiplayerObject* net); // 0x8236A570
// Runs the init steps from the root class down; on a failure undoes the ones that ran and returns 0.
int32_t Object_InitClassChain(Object* object, int32_t type, const ObjCreateParams* params,
                              int32_t unk); // 0x8236A740

// ObjCreateParams_InitNull's 152-byte header, which every class's params start with.
struct ObjCreateParams
{
    uint16_t size;             // 0x00, the params' total size
    char tagName[0x40];        // 0x02
    char definitionName[0x40]; // 0x42, "objDefId_" followed by the class name
    uint8_t unk82[2];
    uint32_t worldAddress; // 0x84, the world, as a 32-bit address
    AssetId assetId;       // 0x88, the asset Asset_AllocCopy copied
    uint32_t notNetworked; // 0x8C
    uint32_t isRemote;     // 0x90
    uint32_t typeBits;     // 0x94
};
static_assert(sizeof(ObjCreateParams) == 0x98);

// The class name ObjectTypes_Find looks up.
inline const char* ObjCreateParams_ClassName(const ObjCreateParams* params)
{
    return params->definitionName + 9;
}

// The avatar class's 448-byte params (AvatarParams_InitDefaults makes them); the classes the levels place extend them.
struct AvatarParams : ObjCreateParams
{
    float position[3];         // 0x98, a position
    float anglesAndScale[4];   // 0xA4
    float modelScale;          // 0xB4
    int32_t modelVariant;      // 0xB8
    int32_t tintIndex;         // 0xBC
    AssetId modelId;           // 0xC0
    uint32_t havokId;          // 0xC4
    AssetId animationId;       // 0xC8
    AssetId animationEventsId; // 0xCC
    uint32_t animSetId;        // 0xD0
    uint32_t calloutsId;       // 0xD4
    uint32_t ragdollId;        // 0xD8
    uint32_t attachedFxId;     // 0xDC
    uint16_t attachedFxBone;   // 0xE0, -1 by default
    uint8_t unkE2[2];
    uint16_t elementId;       // 0xE4
    uint16_t linkedElementId; // 0xE6
    int32_t unkE8;            // 0xE8
    uint8_t unkEC[2];
    uint8_t skipsScriptHandle; // 0xEE
    uint8_t unkEF;
    uint32_t gameRef;               // 0xF0
    uint32_t staysAfterGame;        // 0xF4
    uint32_t scoreContribution;     // 0xF8
    uint32_t takesBodyFromAsset;    // 0xFC
    float restitution;              // 0x100, 0.5 by default
    float friction;                 // 0x104, likewise
    float mass;                     // 0x108
    uint32_t bodyStartsActive;                // 0x10C
    float centerOfMassOffset[3];    // 0x110
    uint32_t hasCollisionSound;     // 0x11C
    char collisionSoundName[0x40];  // 0x120
    uint32_t makesProbe;            // 0x160
    uint32_t isBuoyant;                // 0x164
    uint32_t probeDragLevel;                // 0x168
    uint32_t probeId;               // 0x16C
    char collisionEffectName[0x40]; // 0x170
    float collisionDamageScale;                   // 0x1B0, 1 by default
    uint32_t navigationKind;        // 0x1B4
    uint32_t usableOnline;          // 0x1B8
    uint32_t ownerOnlyOnline;       // 0x1BC
};
static_assert(sizeof(AvatarParams) == 0x1C0);

// One entry of the sorted class name index ObjectTypes_BuildIndex makes, 12 bytes on the Xbox.
struct ObjectTypeIndexEntry
{
    const char* name;
    int32_t type;
    uint32_t unk08;
};

// A type in a block of the class registry, 12 bytes on the Xbox.
struct ObjectTypeRecord
{
    const char* name;
    int32_t parent;         // the type this one derives from
    uint32_t getterAddress; // 0x08, the Xbox address of the class's getter; the getters aren't ported yet
};

// A block of consecutive types, first to end; ObjectTypes_BuildIndex links the second.
struct ObjectTypeBlock // 0x82D99434
{
    const ObjectTypeRecord* entries;
    int32_t count;
    int32_t first;
    int32_t end;
};

extern ObjectTypeBlock g_baseObjectTypeBlock;        // types 0 to 35
extern const ObjectTypeBlock* g_gameObjectTypeBlock; // types 36 to 311, once linked
extern ObjectTypeIndexEntry* g_objectTypeIndex;      // sorted by name
extern int32_t g_objectTypeIndexCount;               // its entry count
extern const char* g_nullObjectTag;                  // "objTag_Null"
extern const char* const kObjectTags[448];           // the other object tags, sorted; tag i + 1 is entry i

void ObjCreateParams_InitNull(ObjCreateParams* params); // 0x8236C3D0
void ObjCreateParams_SetTag(ObjCreateParams* params, int32_t tag); // 0x8236C470, 0 is objTag_Null
void AvatarParams_InitDefaults(AvatarParams* params);                 // 0x822B9B40
void AvatarParams_SetAnglesFromQuat(AvatarParams* params, const Vec4* rotation); // 0x822B9CE8, the angles from a quaternion

ObjCreateParams* Asset_AllocCopy(const AssetId* id); // 0x8224AA08
int32_t ObjectTypes_Find(const char* name); // 0x821E5370
int32_t ObjType_FindByName(const char* name); // 0x82264588
const char* ObjectType_Name(int32_t type);    // 0x8236A4C8
int32_t ObjectType_Parent(int32_t type);      // 0x82245AB8
int ObjectTypes_CompareNames(const void* a, const void* b); // 0x8236A528
void ObjectTypes_BuildIndex();                // 0x8236A3B8
