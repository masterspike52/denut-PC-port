#pragma once

#include <cstdint>

#include "core/asset_id.h"
#include "core/math.h"
#include "game/vehicle_block_class.h"
#include "game/vehicle_block_sounds.h"
#include "game/worlds.h"

struct Rope;

// vehicleBlockStickyBall: fires a ball on a rope that sticks to what it touches, and winds it in again.

constexpr int32_t kBlockMsgStickyBallFullyRetracted = 211; // objMsgId_Banjo_Avatar_StickyBallFullyRetracted
constexpr int32_t kBlockMsgStickyBallFullyExtended = 212;  // objMsgId_Banjo_Avatar_StickyBallFullyExtended
constexpr int32_t kBlockMsgStickyBallFireOut = 215;        // objMsgId_Banjo_Avatar_StickyBallFireOut
constexpr int32_t kBlockMsgStickyBallRopeGrown = 216;      // objMsgId_Banjo_Avatar_StickyBallRopeGrown

struct VehicleBlockStickyBallParams : VehicleBlockParams
{
    float ropeLength;               // 0x3C0, the rope's length
    float unk3C4;                   // 0x3C4, the slide's maxFrictionForce
    float motorForce;               // 0x3C8, and its motor's force
    float unk3CC;                   // 0x3CC
    AssetId ropeAsset;              // 0x3D0, the rope
    Entity_1390_Record windInSound; // 0x3D4, the sound as it winds in
    Entity_1390_Record allInSound;  // 0x414, once it's in
    Entity_1390_Record runOutSound; // 0x454, as it runs out
    Entity_1390_Record allOutSound; // 0x494, once it's all out
    Entity_1390_Record unk4D4;      // 0x4D4
    Entity_1390_Record fireSound;   // 0x514, as it's fired
    float onlineHoldTime;           // 0x554, online, how long it may hold just one thing
    float pulseStartTime;           // 0x558, the time left when the rope starts to pulse
    float pulseSpeed;               // 0x55C, how fast that is
    AssetId fireRumble;             // 0x560, the rumble as it's fired
};
static_assert(sizeof(VehicleBlockStickyBallParams) == 0x564);

// What the block's winch is to do, its state.
enum class StickyBallWinch : int32_t
{
    Free = 0,  // lets the rope run
    In = 1,    // winds it in
    Out = 2,   // winds it out
    LetGo = 3, // has the ball let go, then winds in
    Hold = 4,  // stops it where it is
    Fire = 5,
};

// The block's winch, sliding a rope's first body out of the vehicle or in, a segment at a time.
struct VehicleBlockStickyBall_480
{
    float unk00;           // the slide's maxFrictionForce
    float motorForce;      // 0x04, its motor's force
    float unk08;           // 0x08
    Entity* vehicle;       // 0x0C, the vehicle
    VehicleBlock* block;   // 0x10, the block, told what happens
    Rope* rope;            // 0x14
    float segmentLength;   // 0x18, the first segment's length
    float runOutTime;      // 0x1C, how long it has run out
    float windInTime;      // 0x20, or in, since the last segment
    float pointHoldTime;   // 0x24, how long the ball has been held to a point
    StickyBallWinch state; // 0x28
    int32_t motion;        // 0x2C, 1 while it winds in and 2 while a held ball runs out
    HavokReferencedObject* constraint; // 0x30, the constraint between the vehicle and the first body
    Vec4 localPosition;     // 0x40, where it is on the vehicle
    Vec4 localRotation;     // 0x50, and its rotation
    int32_t isWoundIn;      // 0x68, set while the rope is wound in
    int32_t isAllOut;       // 0x6C, set once it's all out
    int32_t awaitsFirstRun; // 0x70, set until it first runs
    int32_t isStill;        // 0x74, set while it stands still
    int32_t unk78;          // 0x78
    int32_t unk7C;          // 0x7C
    int32_t usesSlide;      // 0x80, set when constraint is a slide, else it's a ball and socket
};

// 1872 bytes on the Xbox.
struct VehicleBlockStickyBall : VehicleBlock
{
    VehicleBlockStickyBall_480 winch;      // 0x480
    int32_t unk510;                        // 0x510, 19
    int32_t unk514;                        // 0x514, 20
    Rope* rope;                            // 0x540, made as it's first put into a world
    int32_t needsWinchBody;                // 0x544, set until its winch has the rope's first body
    int32_t needsWindIn;                   // 0x548, set until it has first been wound in after that
    AssetId ropeAsset;                     // 0x54C
    float ropeLength;                      // 0x550, the rope's length
    Entity_1390_Handle* windInSoundHandle; // 0x554, the sound as it winds in
    Entity_1390_Record windInSound;        // 0x558
    Entity_1390_Handle* allInSoundHandle;  // 0x598, once it's in
    Entity_1390_Record allInSound;         // 0x59C
    Entity_1390_Handle* runOutSoundHandle; // 0x5DC, as it runs out
    Entity_1390_Record runOutSound;        // 0x5E0
    Entity_1390_Handle* allOutSoundHandle; // 0x620, once it's all out
    Entity_1390_Record allOutSound;        // 0x624
    Entity_1390_Handle* unk664;            // 0x664
    Entity_1390_Record unk668;             // 0x668
    Entity_1390_Handle* fireSoundHandle;   // 0x6A8, as it's fired
    Entity_1390_Record fireSound;          // 0x6AC
    AssetId fireRumble;                    // 0x6EC
    int32_t soundMotion;                   // 0x6F0, the winch's motion the sound playing is for
    int32_t lastMotion;                    // 0x6F4, and what it was last
    float motionChangeTime;                // 0x6F8, the time since that changed
    int32_t wantsFire;                     // 0x6FC, set to fire it at the next step
    int32_t buttonIsHeld;                  // 0x700, set while its button is held
    int32_t canWindIn;                     // 0x704, set while it's out with its way in clear
    int32_t hasFired;                      // 0x708, set once that has fired it
    int32_t fireIsRemote;                  // 0x70C, set when wantsFire came from its net object
    float grabbedTimeLeft;                 // 0x710, runs down after a player took hold of the rope
    float letGoTimeLeft;                   // 0x714, runs down while it's made to let go
    float holdTimeLeft;                    // 0x718, online, the time left to hold what it does
    float onlineHoldTime;                  // 0x71C, and what that starts from
    float pulseStartTime;                  // 0x720
    float pulseSpeed;                      // 0x724
    Vec4 tautPull;                         // 0x730, how hard the taut rope pulls
    float tautPullTime;                    // 0x740, how long that still counts
    HavokReferencedObject* phantom; // 0x744, a sphere phantom kept in front of the block
};

const ObjectClass* VehicleBlockStickyBall_GetClass();                                // 0x826201B8
void vehicleBlockStickyBall_InitClass(VehicleBlockTable* table);                     // 0x82620200
void vehicleBlockStickyBall_GetSize(ObjectSizes* sizes);                             // 0x826201A0
int32_t vehicleBlockStickyBall_Init(Object* object, const ObjCreateParams* params);  // 0x82620300
void vehicleBlockStickyBall_Destroy(Object* object);                                 // 0x82620520
void vehicleBlockStickyBall_HandleMessage(Object* object, void* message);            // 0x82620580
int32_t vehicleBlockStickyBall_Slot5(VehicleBlock* block, Entity* vehicle, uint32_t position,
                                     int32_t rotation, uint32_t* shift, uint32_t flags); // 0x82620878
void vehicleBlockStickyBall_Slot6(VehicleBlock* block, Entity* vehicle, GameWorld* world); // 0x826209B8
void vehicleBlockStickyBall_Slot7(VehicleBlock* block, Entity* vehicle, float dt); // 0x82620A98
void vehicleBlockStickyBall_Slot8(VehicleBlock* block, Entity* vehicle, float dt); // 0x826210D8
void vehicleBlockStickyBall_Slot9(VehicleBlock* block, Entity* vehicle, GameWorld* world);  // 0x82621490
void vehicleBlockStickyBall_Slot10(VehicleBlock* block, Entity* vehicle, GameWorld* world); // 0x826215E0
void vehicleBlockStickyBall_Slot18(VehicleBlock* block, Entity* vehicle, int32_t index); // 0x826216C8
void vehicleBlockStickyBall_Slot19(VehicleBlock* block, Entity* vehicle, int32_t index); // 0x826216E0
int32_t vehicleBlockStickyBall_Slot24(VehicleBlock* block, Entity* vehicle);             // 0x826216F8
void vehicleBlockStickyBall_Slot20(VehicleBlock* block, Entity* vehicle, int32_t* pair); // 0x82621740
void vehicleBlockStickyBall_Slot21(VehicleBlock* block, Entity* vehicle, int32_t* pair); // 0x82621778
void vehicleBlockStickyBall_InitClass_callback_helper_826217C0(VehicleBlockStickyBall* block); // 0x826217C0, it's fired
void vehicleBlockStickyBall_shared_826218B0(VehicleBlockStickyBall* block);                    // 0x826218B0, it's back in
// The point so far in front of the block on its vehicle, and its turn there.
void vehicleBlockStickyBall_InitClass_callback_helper_826219B8(const VehicleBlockStickyBall* block, Vec4* position,
                                                               Vec4* rotation, float distance); // 0x826219B8
void vehicleBlockStickyBall_InitClass_callback_helper_82621B30(Entity* vehicle,
                                                               VehicleBlockStickyBall* block); // 0x82621B30, silences it

// A rope of the asset and length ending in a sticky ball, or null.
Rope* vehicleBlockStickyBall_InitClass_callback_helper_8253D4C0(GameWorld* world, const AssetId* asset,
                                                                const Vec4* position, float length); // 0x8253D4C0

// The winch.
void vehicleBlockStickyBall_InitClass_callback_helper_82550668(VehicleBlockStickyBall_480* winch,
                                                               float dt); // 0x82550668, its step
void vehicleBlockStickyBall_InitClass_callback_helper_82550CC0(VehicleBlockStickyBall_480* winch); // 0x82550CC0, fires
// Puts the first body in its place; 0 while the rope has none.
int32_t vehicleBlockStickyBall_shared_82550D90(VehicleBlockStickyBall_480* winch);              // 0x82550D90
void vehicleBlockStickyBall_shared_helper_82550E88(VehicleBlockStickyBall_480* winch);          // 0x82550E88, all in
void vehicleBlockStickyBall_shared_82550F40(VehicleBlockStickyBall_480* winch);                 // 0x82550F40, a slide
void vehicleBlockStickyBall_CreateBallSocketConstraint(VehicleBlockStickyBall_480* winch);      // 0x825514A8
void vehicleBlockStickyBall_DestroyConstraint(VehicleBlockStickyBall_480* winch);               // 0x82551670
// Puts the body before the first where it's about to come out.
void vehicleBlockStickyBall_InitClass_callback_helper_82551728(const VehicleBlockStickyBall_480* winch); // 0x82551728
// The point so far along the winch, in the world, and its rotation, with turn that of a segment.
void vehicleBlockStickyBall_shared_825518D8(const VehicleBlockStickyBall_480* winch, Vec4* position, Vec4* rotation,
                                            int32_t turn, float distance); // 0x825518D8
void vehicleBlockStickyBall_InitClass_callback_helper_82551BD0(const VehicleBlockStickyBall_480* winch, Vec4* position,
                                                               Vec4* end); // 0x82551BD0, and a rope's length on
bool vehicleBlockStickyBall_InitClass_callback_helper_82551CF8(
    const VehicleBlockStickyBall_480* winch); // 0x82551CF8, whether the first body has turned back
bool vehicleBlockStickyBall_InitClass_callback_helper_82551F00(
    const VehicleBlockStickyBall_480* winch); // 0x82551F00, whether the rope is coming apart
void vehicleBlockStickyBall_InitClass_callback_helper_82551FF0(
    const VehicleBlockStickyBall_480* winch); // 0x82551FF0, sets how stiff its chain is
