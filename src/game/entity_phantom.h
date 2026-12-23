#pragma once

#include <cstdint>

#include "core/inline_array.h"
#include "core/math.h"

struct Entity;
struct EntityAudioPoint10;

constexpr int32_t kEntityPhantomCylinder = 1;
constexpr int32_t kEntityPhantomBox = 2;
constexpr int32_t kEntityPhantomSphere = 3;

// The entities in a cylinder, box or sphere that goes along with an entity, found through an hkpAabbPhantom round
// it. 208 bytes on the Xbox.
struct EntityPhantom // 0x823A73C0
{
    Entity* entity;                       // 0x00, the entity it goes along with, which it never holds
    const EntityAudioPoint10* modelPoint; // 0x04, the point of its model it follows, or null for offset
    int32_t shape;                        // 0x08, a kEntityPhantom shape
    float sizeX;                          // 0x0C, a box's size in x
    float sizeY;                          // 0x10, in y, or a cylinder's length along its y axis
    float sizeZ;                          // 0x14, in z
    float radius;                         // 0x18, a cylinder's or sphere's radius
    int32_t isSetUp;                      // 0x1C, set once it's set up
    int32_t skipsRopeHeld;                // 0x20, set, it leaves out the entities a rope holds
    int32_t takesChildren;                // 0x24, set, it takes the entities' children too
    int32_t skipsNextUpdate;              // 0x28, set, the next update does nothing
    Vec4 offset;                          // 0x30, where it is on the entity without modelPoint
    float angles[3];                      // 0x40, the angles added to the entity's without modelPoint
    int32_t hasOwnPosition;               // 0x4C, set while ownPosition is its place
    int32_t hasOwnAngles;                 // 0x50, set while ownAngles is its angles
    Vec4 ownPosition;                     // 0x60
    float ownAngles[3];                   // 0x70
    void* phantom;                        // 0x7C, its hkpAabbPhantom
    Vec4 box[2];                          // 0x80, the phantom's box, min and max
    InlineArray entities;                 // 0xA0, the entities in it, Entity pointers
    InlineArray takenTags;                // 0xB4, the object tags it takes; any while empty
    uint32_t filterInfo;                  // 0xC8, the phantom's collision filter info
    int32_t (*accepts)(Entity* entity); // 0xCC, 0 leaves the entity out; may be null
};

// Sets up a cylinder; nothing happens when it already is.
void Common_util_823A73C0(EntityPhantom* phantom, Entity* entity, float length, float radius,
                          const EntityAudioPoint10* point, const Vec4* offset, int32_t skipsRopeHeld,
                          uint32_t filterInfo); // 0x823A73C0
// Likewise a box.
void Common_util_823A7450(EntityPhantom* phantom, Entity* entity, float x, float y, float z, const Vec4* offset,
                          const float* angles, int32_t skipsRopeHeld, uint32_t filterInfo); // 0x823A7450
void Common_util_823A7500(EntityPhantom* phantom); // 0x823A7500, adds its hkpAabbPhantom to the world
void Common_util_823A75A0(EntityPhantom* phantom); // 0x823A75A0, lets go of everything
bool Common_util_823A7620(EntityPhantom* phantom, const void* entity); // 0x823A7620, drops the entity from its list
void Common_shared_823A7698(EntityPhantom* phantom);                 // 0x823A7698, makes its arrays
// Finds the entities in it again, at the position and angles from now on where given.
void Common_util_821F4F80(EntityPhantom* phantom, const Vec4* position, const float* angles); // 0x821F4F80
void Common_util_helper_8221D6D8(EntityPhantom* phantom);                 // 0x8221D6D8
void Common_util_helper_823A7700(EntityPhantom* phantom, Entity* entity); // 0x823A7700, adds it if it's taken
bool Common_util_helper_823A77B0(const EntityPhantom* phantom, Entity* entity); // 0x823A77B0, whether it's taken
bool Common_util_helper_823A7BA0(const EntityPhantom* phantom, Entity* entity); // 0x823A7BA0, whether it's in it
void Common_shared_823A7898(const EntityPhantom* phantom, Vec4* min, Vec4* max); // 0x823A7898, the box round it
Vec4 EntityAvatarWorldOfSportDartboardPlatform_util_8221D7D0(const EntityPhantom* phantom); // 0x8221D7D0, its place
float* EntityAvatarNuttyAcresCoconutCocoon_util(float* out, const EntityPhantom* phantom);  // 0x8221FA08, its angles
// The entity's position in the volume's own space.
void EntityAvatarWorldOfSportDartboardPlatform_util(const EntityPhantom* phantom, const Entity* entity,
                                                    Vec4* out); // 0x8221D420
