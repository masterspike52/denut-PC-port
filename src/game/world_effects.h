#pragma once

#include <cstdint>

#include "game/worlds.h"

struct Entity;
struct ModelInstance;

struct D3DDevice;
struct TextureAsset;

// Effect type 18's world object (vtable 0x82113AE8), 0x4860 bytes on the Xbox: "gravityGunTexture" beams from the
// first entity's "swordtrail" to the second's "wrenchtarget", wound with "electricbolt" strands and lit.
class GravityGunBeam final : public LinkedWorldObject
{
public:
    // A null to with no target makes it wait for UpdateLocators' fixed ends; bolts below 1 go by to's size.
    GravityGunBeam(GameWorld* world, Entity* from, Entity* to, int32_t colour, int32_t bolts, int32_t follow,
                  bool light, const Vec4* target, bool offset); // 0x82307258
    ~GravityGunBeam() override; // 0x823075A8, the deleting form of 0x82307600
    int32_t Update(float frameTime, int32_t index) override;       // 0x82307698
    void BeginDraw(const RenderFrameMessage* message) override;       // 0x82307D48
    void Draw(const RenderFrameMessage* message, int32_t slot) override; // 0x82307E88
    void HandleMessage(void* message) override;                           // 0x823082C0

    // A point of a strand, 48 bytes on the Xbox.
    struct Point
    {
        Vec4 position; // 0x00, where it is
        Vec4 target;   // 0x10, where it's pulled to
        Vec4 velocity; // 0x20, its velocity
    };
    // 32 points along a curve and the 22 wobbles of its two side strands, 0x760 bytes on the Xbox.
    struct Strand
    {
        Point points[32];    // 0x00
        Vec4 sideDrifts[22]; // 0x600, 11 per side strand
    };
    // A beam another effect can lay over the main one, 0x7B0 bytes on the Xbox.
    struct Beam
    {
        Vec4 start;      // 0x00, its start
        Vec4 leaveFrom;  // 0x10, with leaveTo, the direction it leaves in
        Vec4 leaveTo;    // 0x20
        Vec4 end;        // 0x30, its end while hasEnd is set
        uint8_t hasEnd;  // 0x40
        uint8_t isShown; // 0x41, set while it's shown
        uint8_t isLaid;  // 0x42, set once its points have been laid
        uint8_t unk43[0xD];
        Strand strand;   // 0x50
    };
    // A strand as drawn: its 32 points, then its side strands' 22, 0x360 bytes on the Xbox.
    struct Drawn
    {
        Vec4 points[32];     // 0x00
        Vec4 sidePoints[22]; // 0x200
    };
    // What Update last saw for a viewport slot, which Draw draws with; 0x1100 bytes on the Xbox.
    struct Values
    {
        Drawn bolts[3];          // 0x00, the bolts
        Drawn firstBeam;         // 0xA20, beam 0
        Drawn secondBeam;        // 0xD80, beam 1
        float scroll;            // 0x10E0
        float sideStart;         // 0x10E4, a random 0 to 1 the side strands' v starts from
        int32_t drawsFirstBeam;  // 0x10E8, set while beam 0 is shown and laid
        int32_t drawsSecondBeam; // 0x10EC, likewise for beam 1
        int32_t boltCount;       // 0x10F0, the bolts
        int32_t wasStepped;      // 0x10F4, set when Update stepped it for the slot
        uint8_t unk10F8[8];
    };

    Vec4 start;                 // 0x50, the start
    Vec4 leaveDirection;        // 0x60, the direction the curve leaves the start in
    Vec4 end;                   // 0x70, the end
    Vec4 fixedEnd;              // 0x80, the fixed end while hasFixedEnd is set
    Vec4 defaultLeaveDirection; // 0x90, leaveDirection when the start has no "swordtrail"
    Entity* fromEntity;         // 0xA0, the entity it starts from
    Entity* toEntity;           // 0xA4, the entity it ends at
    float scroll;               // 0xA8, the beam's v scroll, 0 to 1 at three a second
    uint8_t hasFixedEnd;        // 0xAC, set while fixedEnd holds the end; Update clears it
    uint8_t unkAD[3];
    int32_t colourKind;         // 0xB0, the colours: 1 blue, 2 red, others yellow
    uint8_t unkB4[0xC];
    Beam beams[2];             // 0xC0
    TextureAsset* beamTexture; // 0x1020, "gravityGunTexture"
    TextureAsset* boltTexture; // 0x1024, "electricbolt"
    int32_t followMode;        // 0x1028, how strand points follow: 1 eases, 2 jumps, others spring only
    uint8_t hasNoEntities;     // 0x102C, set when made with neither entity
    uint8_t mayStep;           // 0x102D, while hasNoEntities is set it only steps once this is
    uint8_t isStopped;         // 0x102E, set once stopped
    uint8_t unk102F;
    Strand boltStrands[3]; // 0x1030, the bolts
    int32_t boltCount;     // 0x2650, how many bolts, 1 to 3
    int32_t lightHandle;   // 0x2654, the light's handle, or -1
    float lightFade;       // 0x2658, the light's fade
    uint8_t unk265C[4];
    Values slotValues[2]{};   // 0x2660, per viewport slot
};

// Fills a strand's targets along a curve: the bolt's from start to end, bowed out for the first two of several;
// with a beam, the beam's from its start to its end. The Xbox returns the effect.
void GravityGunBeam_SetStrandTargets(GravityGunBeam* effect, int32_t bolt, GravityGunBeam::Beam* beam); // 0x82308640
// Finds the ends, or with fixedEnds points leaveDirection from the start to the end; then center and radius.
void GravityGunBeam_UpdateLocators(GravityGunBeam* effect, bool fixedEnds); // 0x823083A8
void GravityGunBeam_SnapBoltsToTargets(GravityGunBeam* effect); // 0x82308D78, lays the bolts' points on their targets
// Steps a strand's points towards their targets and its side strands' wobbles, writing what's drawn.
void GravityGunBeam_StepStrand(GravityGunBeam* effect, GravityGunBeam::Strand* strand, GravityGunBeam::Drawn* drawn,
                          float frameTime, float wobble); // 0x82308E10
void GravityGunBeam_StepBeam(GravityGunBeam* effect, GravityGunBeam::Beam* beam, GravityGunBeam::Drawn* drawn,
                              const GravityGunBeam::Drawn* other, float frameTime); // 0x82307C78
// Writes one half of a strand's ribbon, 64 vertices; colour picks the kind's colours.
void GravityGunBeam_PutRibbonHalf(GravityGunBeam* effect, void** vertices, const Vec4* points, bool side, int32_t slot,
                              int32_t colour, uint8_t alpha, float width, const Vec4& eye); // 0x82308878
// Draws the two side strands as ribbons of 22 vertices each.
void GravityGunBeam_DrawSideStrands(GravityGunBeam* effect, D3DDevice* device, const Vec4* points, int32_t slot,
                                       int32_t colour, uint8_t alpha, float width,
                                       const Vec4& eye); // 0x82308B38

void GravityGunBeam_Stop(void* effect); // 0x82308350

// Effect type 30's world object (vtable 0x82113BD0), 0x80 bytes on the Xbox: draws the screen blurred through
// "textureblendtowhite". Pool 21's handles record fade, scale and secondFade, and replays ease them.
class ScreenBlurEffect final : public LinkedWorldObject
{
public:
    ScreenBlurEffect(GameWorld* world, float length, float scale, bool rising); // 0x82311828
    ~ScreenBlurEffect() override;                         // 0x82311910
    int32_t Update(float frameTime, int32_t index) override; // 0x82311968
    void BeginDraw(const RenderFrameMessage*) override {}
    void Draw(const RenderFrameMessage* message, int32_t slot) override;           // 0x82311A30

    // What Update last saw for a viewport slot, which Draw draws with.
    struct Values
    {
        float fade;       // 0x00
        float scale;      // 0x04
        float secondFade; // 0x08
    };

    float fade;                // 0x50, Math_Remap of elapsedTime over duration: 0 to 1 with isRising set, else 1 to 0
    float elapsedTime;         // 0x54, the time so far
    float duration;            // 0x58, the length
    float scale;               // 0x5C, scales fade in pixel constant 0
    float secondFade;          // 0x60, pixel constant 1's; follows fade while secondFollowsFade is set
    uint8_t isStopped;         // 0x64, set by a replay to stop it; Update returns it while holdsValues is set
    uint8_t isRising;          // 0x65
    uint8_t holdsValues;       // 0x66, set for a negative length or once a replay sets the values, which Update holds
    uint8_t secondFollowsFade; // 0x67
    Values slotValues[2]{}; // 0x68, per viewport slot
};

struct TextureAsset;

// Effect type 29's world object (vtable 0x82113C00), 0x900 bytes on the Xbox: screen corruption. Kind 0 draws
// shifted blocks of the frame; kinds 1 and 2 shake the frame and sweep "corruptionstatic" lines over it.
class ScreenCorruptionEffect final : public LinkedWorldObject
{
public:
    ScreenCorruptionEffect(GameWorld* world, bool endsWhenTold, float length, uint32_t kind, int32_t slot); // 0x82311F68
    ~ScreenCorruptionEffect() override; // 0x82312278, the deleting form of 0x823122D0
    int32_t Update(float frameTime, int32_t index) override;                                        // 0x823126D0
    void BeginDraw(const RenderFrameMessage* message) override;                                        // 0x82312B98
    void Draw(const RenderFrameMessage* message, int32_t slot) override;                          // 0x82312CA0

    // A rectangle of the frame drawn with its texture coordinates shifted, 32 bytes on the Xbox.
    struct Block
    {
        float x;         // 0x00, x, as a fraction of the viewport
        float y;         // 0x04, y
        float width;     // 0x08, the width
        float height;    // 0x0C, the height
        float uOffset;   // 0x10, added to its u
        float vOffset;   // 0x14, added to its v
        float timeLeft;  // 0x18, the time until RandomizeBlock moves it
        uint32_t colour; // 0x1C, the colour, opaque or clear
    };
    // A strip of "corruptionstatic" across the screen, 16 bytes on the Xbox.
    struct Line
    {
        float centre;     // 0x00, its centre in clip space, wrapped into -1 to 1
        float halfHeight; // 0x04, half its height
        float uStart;     // 0x08, its u at the left edge
        uint8_t isThin;   // 0x0C, 1 for kind 1's, 0 for kind 2's
    };
    // Kind 0's state at 0x50, 0x220 bytes on the Xbox.
    struct Blocks
    {
        Vec4 tint;          // 0x00, pixel shader constant 0's tint
        Block blocks[16];   // 0x10
        float tintTimeLeft; // 0x210, the time until tint changes
        uint8_t unk214[0xC];
    };
    // Kinds 1 and 2's state at 0x270, 0xB0 bytes on the Xbox.
    struct Lines
    {
        Line lines[10];  // 0x00, as many as lineCount says are in use
        float shakeX;    // 0xA0, the frame's shake across
        float shakeY;    // 0xA4, and down
        float lineCount; // 0xA8, the line count, as a float
        float drift;     // 0xAC, kind 2's drift per frame
    };
    // What Update last saw for a viewport slot, which Draw draws with; 0x2E0 bytes on the Xbox.
    struct Values
    {
        Blocks blockValues;      // 0x00
        Lines lineValues;        // 0x220
        uint32_t corruptionKind; // 0x2D0, the kind
        uint8_t unk2D4[0xC];
    };

    static void RandomizeBlock(Block* block, bool first); // 0x82312328

    Blocks blockState;           // 0x50
    Lines lineState;             // 0x270
    float timeLeft;              // 0x320, the time left
    float elapsedTime;           // 0x324, the time so far
    TextureAsset* staticTexture; // 0x328, "corruptionstatic" for kinds 1 and 2
    uint32_t corruptionKind;     // 0x32C, the kind: 0 to 2 draw, the rest only count down
    int32_t onlySlot;            // 0x330, the viewport slot it draws in, -1 for every one
    uint8_t endsWhenTold;        // 0x334, set: Update returns isStopped instead of whether the time ran out
    uint8_t isStopped;           // 0x335
    Values slotValues[2]{};      // 0x340, per viewport slot
};

// Effect type 7's world object (vtable 0x82113A20), 0xB0 bytes on the Xbox: six sprites circling over an entity,
// fading in and, once told to stop or the entity goes, out.
class CirclingSpritesEffect final : public LinkedWorldObject
{
public:
    CirclingSpritesEffect(GameWorld* world, Entity* target, const AssetId* texture, int32_t unk); // 0x82303798
    ~CirclingSpritesEffect() override; // 0x823038A0, the deleting form of 0x823038F8
    int32_t Update(float frameTime, int32_t index) override;               // 0x82303950
    void BeginDraw(const RenderFrameMessage* message) override;               // 0x82303A70
    void Draw(const RenderFrameMessage* message, int32_t slot) override; // 0x82303BC8
    void HandleMessage(void* message) override;                                   // 0x823040A8

    // What Update last saw for a viewport slot, 32 bytes on the Xbox.
    struct Values
    {
        Vec4 position;     // 0x00, center
        float fadeLevel;   // 0x10
        float circleAngle; // 0x14
        uint8_t unk18[8];
    };

    Entity* followedEntity;      // 0x50, the entity followed, null once it's gone
    TextureAsset* spriteTexture; // 0x54, held three world steps more once it's gone
    int32_t isStopped;           // 0x58, set to fade out
    int32_t unk5C;               // 0x5C
    float fadeLevel;             // 0x60, the fade
    float circleAngle;           // 0x64, the circle's turn
    float circleScale;           // 0x68, the circle's scale: 0.7 of entityHeight plus 0.5
    float entityHeight;          // 0x6C, the entity's height over its point
    Values slotValues[2]{};      // 0x70, per viewport slot
};

// LevelTubes_Add's tube (vtable 0x820017DC), 0x210 bytes on the Xbox: an eight-sided textured ring swept
// from ropeStart to ropeEnd through four joints, whose heights swing while swayLevel pulses.
class TightropeEffect final : public LinkedWorldObject
{
public:
    TightropeEffect(GameWorld* world, const AssetId* texture, const Vec4& from, const Vec4& to); // 0x82315F50
    ~TightropeEffect() override; // 0x82316288, the deleting form of 0x823162E0
    int32_t Update(float frameTime, int32_t index) override;               // 0x821EF5A0
    void BeginDraw(const RenderFrameMessage* message) override;               // 0x82316338
    void Draw(const RenderFrameMessage* message, int32_t slot) override; // 0x82316528

    // A joint: how far along the tube it sits, 0 to 1, and how far up it's pushed.
    struct Joint
    {
        float along;  // 0x00
        float height; // 0x04
    };
    // A ring corner: its offset from the tube's centre line and its normal, in x to z.
    struct RingCorner
    {
        Vec4 offset; // 0x00
        Vec4 normal; // 0x10
    };

    Vec4 ropeStart;            // 0x50, the start
    Vec4 ropeEnd;              // 0x60, the end
    TextureAsset* ropeTexture; // 0x70, held three world steps more once it's gone
    float textureRepeat;       // 0x74, the texture's repeat along the length: the length times 10 / pi
    float ropeLength;          // 0x78, the length
    uint8_t wantsKick;         // 0x7C, set to kick the middle joints down by a 20th of the length
    uint8_t isSwayRising;      // 0x7D, while set swayLevel rises, else it falls
    uint8_t unk7E[2];
    float swayLevel;          // 0x80, 0 to 1
    float unk84;
    float sway;               // 0x88, swayLevel times a sine of the world time
    float bendError;          // 0x8C, over 0.2 swayLevel rises three times as fast
    Joint joints[4];          // 0x90, at 0, 1/3, 2/3 and 1
    float jointVelocities[4]; // 0xB0, how fast the middle joints' heights change
    uint8_t isStopped;        // 0xC0, set to end it
    uint8_t unkC1[0xF];
    RingCorner ringCorners[8]; // 0xD0
    Joint slotJoints[2][4];    // 0x1D0, joints as Update last saw it, per viewport slot
};

// Effect type 14's world object (vtable 0x82113A3C), 0x38A0 bytes on the Xbox: a trail of up to 64 wisps dropped
// from an entity's nodes every 40th of a second, each a strip of four jittering points living half a second.
class WispTrailEffect final : public LinkedWorldObject
{
public:
    WispTrailEffect(GameWorld* world, Entity* target, const AssetId* texture); // 0x823045C0
    ~WispTrailEffect() override; // 0x823046F8, the deleting form of 0x82304750
    int32_t Update(float frameTime, int32_t index) override;               // 0x823047A8
    void BeginDraw(const RenderFrameMessage* message) override;               // 0x82304CB8
    void Draw(const RenderFrameMessage* message, int32_t slot) override; // 0x82304E48
    void HandleMessage(void* message) override;                                   // 0x82304C68

    static constexpr int kWisps = 64;
    static constexpr int kWispPoints = 4;

    // A wisp: per point the two angles it leans out at, and where it sits.
    struct Wisp
    {
        float pitches[kWispPoints]; // 0x00, the first angle
        float yaws[kWispPoints];    // 0x10, the second angle
        Vec4 position;              // 0x20, moves with the entity
        const void* sourceNode;     // 0x30, the node it came from
        float timeLeft;             // 0x34, the time left
        float reach;                // 0x38, its reach, from the node
        int32_t isNew;              // 0x3C, set for its first step, which doesn't move it
    };
    // A wisp as Update last saw it for a viewport slot.
    struct WispValues
    {
        Vec4 points[kWispPoints]; // 0x00
        float textureOffset;      // 0x40, a random texture offset while moving, else 0
        float halfWidth;          // 0x44, the strip's half width
        uint8_t alpha; // 0x48, the alpha: 255 at a quarter second left, 0 at none or half
        uint8_t unk49[7];
    };
    struct SlotValues
    {
        WispValues wisps[kWisps]; // 0x00
        int32_t oldestWisp;       // 0x1400
        int32_t nextWisp;         // 0x1404
        uint8_t unk1408[8];
    };

    Vec4 lastPosition;         // 0x50, center before the last step
    Entity* followedEntity;    // 0x60, the entity followed, null once it's gone
    float bankedTime;          // 0x64, time banked towards the next wisp
    const void* lastNode;      // 0x68, the last node a wisp came from
    TextureAsset* wispTexture; // 0x6C, held three world steps more once it's gone
    Wisp wisps[kWisps];        // 0x70, a ring from oldestWisp up to nextWisp
    int32_t oldestWisp;        // 0x1070, the oldest wisp
    int32_t nextWisp;          // 0x1074, where the next one goes
    uint8_t isStopped;         // 0x1078, set to stop dropping wisps; done once the last goes
    uint8_t unk1079[7];
    SlotValues slotValues[2]{}; // 0x1080, per viewport slot
};

// Effect type 20's world object (vtable 0x82113A70), 0x40F0 bytes on the Xbox: up to 128 spinning
// "flameParticleTexture" sprites emitted 90 a second while SetEmission's time lasts, lit by a light of its own.
class FlameParticlesEffect final : public LinkedWorldObject
{
public:
    explicit FlameParticlesEffect(GameWorld* world);                   // 0x823050F0
    ~FlameParticlesEffect() override; // 0x82305220, the deleting form of 0x82305278
    int32_t Update(float frameTime, int32_t index) override;               // 0x823052E8
    void BeginDraw(const RenderFrameMessage* message) override;               // 0x823059F8
    void Draw(const RenderFrameMessage* message, int32_t slot) override; // 0x82305B48
    void QueryWorld() override;                                                // 0x82306190
    void SetEmission(const Vec4& point, const Vec4& velocity, const Vec4& drift, float startSize, float endSize,
                     float life, float time); // 0x82305F48

    static constexpr int kParticles = 128;

    struct Particle
    {
        Vec4 position;  // 0x00, where it is
        float angle;    // 0x10, its turn
        float timeLeft; // 0x14, the time left
        float cutLife;  // 0x18, life cut by maxDistance, which still counts towards its size and fade
        uint8_t unk1C[4];
    };
    struct ParticleMotion
    {
        Vec4 velocity;      // 0x00, its velocity
        float angularSpeed; // 0x10, how fast it turns
        uint8_t unk14[0xC];
    };
    struct SlotValues
    {
        Particle particles[kParticles]; // 0x0000
        int32_t oldestParticle;         // 0x1000
        int32_t nextParticle;           // 0x1004
        uint8_t unk1008[8];
    };

    Vec4 emitPosition;              // 0x50, where particles come from
    Vec4 emitVelocity;              // 0x60, their velocity
    Vec4 emitDrift;                 // 0x70, how fast emitPosition moves while emitting
    Vec4 lightPosition;             // 0x80, the light's position, easing towards center
    Particle particles[kParticles]; // 0x90, a ring from oldestParticle up to nextParticle
    ParticleMotion particleMotions[kParticles]; // 0x1090
    Vec4 traceDirection; // 0x2090, QueryWorld's direction
    uint8_t wantsTrace;  // 0x20A0, set for QueryWorld to measure maxDistance
    uint8_t isActive;    // 0x20A1, set while emitting or any particle lives
    uint8_t isStopped;   // 0x20A2, what Update returns
    uint8_t unk20A3;
    int32_t lightHandle;        // 0x20A4, the light's handle, -1 for none
    float firstSize;            // 0x20A8, the size at the start, 1.41 times SetEmission's
    float lastSize;             // 0x20AC, the size at the end, likewise
    float particleLife;         // 0x20B0, a particle's life: SetEmission's plus 0.3
    float emissionTimeLeft;     // 0x20B4, the emission time left
    float emitSpeed;            // 0x20B8, emitVelocity's length
    int32_t oldestParticle;     // 0x20BC, the oldest particle
    int32_t nextParticle;       // 0x20C0, where the next one goes
    float bankedTime;           // 0x20C4, time banked towards the next particles
    float maxDistance;          // 0x20C8, how far particles go; 100 until QueryWorld measures it
    TextureAsset* flameTexture; // 0x20CC, held three world steps more once it's gone
    SlotValues slotValues[2]{}; // 0x20D0, per viewport slot
};

// Effect type 21's world object (vtable 0x821139E8), 0x450 bytes on the Xbox: three "chargeupring" rings and 80
// "chargeupparticle" sprites gathering on an entity, which fade out once it goes.
class ChargeUpEffect final : public LinkedWorldObject
{
public:
    ChargeUpEffect(GameWorld* world, Entity* target, float scale); // 0x82301548
    ~ChargeUpEffect() override; // 0x82301738, the deleting form of 0x82301790
    int32_t Update(float frameTime, int32_t index) override;               // 0x82301808
    void BeginDraw(const RenderFrameMessage* message) override;               // 0x823018E8
    void Draw(const RenderFrameMessage* message, int32_t slot) override; // 0x82301A78
    void HandleMessage(void* message) override;                                   // 0x82301FA0

    static constexpr int kSparks = 80;

    struct Spark
    {
        float angle; // 0x00, the angle round the entity it comes from
        float lift;  // 0x04, -0.5 to 0.5, its sine raising it
        float phase; // 0x08, 0 to 1, its phase against sparkPhase
    };
    // What Update last saw for a viewport slot.
    struct Values
    {
        float ringPhase;  // 0x00
        float fadeLevel;  // 0x04
        float sparkPhase; // 0x08
    };

    Entity* followedEntity;     // 0x50, the entity followed, null once it's gone
    TextureAsset* ringTexture;  // 0x54, "chargeupring", held three world steps more once it's gone
    TextureAsset* sparkTexture; // 0x58, "chargeupparticle", likewise
    float effectScale;          // 0x5C, the scale
    float ringPhase;            // 0x60, the rings' phase, falling 0.9 a second and wrapping at 0 to 1
    float fadeLevel;            // 0x64, the fade: up 1.1 a second to 1, and down once isStopped is set
    float sparkPhase;           // 0x68, the sparks' phase, falling 1.7 a second and wrapping at 0 to 1
    int32_t isStopped;          // 0x6C, set once the entity goes
    Spark sparks[kSparks];      // 0x70
    Values slotValues[2]{};     // 0x430, per viewport slot
};

// Effect type 12's world object (vtable 0x82113B7C), 0x90 bytes on the Xbox: points drifting through a box round
// the camera, drawn tile by tile as "pointspritepollen" sprites.
class PollenEffect final : public LinkedWorldObject
{
public:
    PollenEffect(GameWorld* world, const AssetId* texture, int32_t count, float size, float unk,
                  float alpha, float speed, int32_t mode);              // 0x8230E488
    ~PollenEffect() override; // 0x8230E6F0, the deleting form of 0x8230E748
    int32_t Update(float frameTime, int32_t index) override;               // 0x8230E7B0
    void PrepareDraw(const RenderFrameMessage* message, int32_t slot) override; // 0x8230E7E0
    void BeginDraw(const RenderFrameMessage* message) override;               // 0x8230E9C8
    void Draw(const RenderFrameMessage* message, int32_t slot) override; // 0x8230EBA8

    struct Particle
    {
        Vec4 position; // 0x00, its place, as fractions of the box
        Vec4 velocity; // 0x10, its velocity in the same units
    };
    // What Update last saw for a viewport slot.
    struct Values
    {
        int32_t isHidden; // 0x00, the world objects' hidesAmbientEffects; nothing is drawn while it's set
        float frameTime;  // 0x04, the frame time
    };

    TextureAsset* pollenTexture; // 0x50
    int32_t particleCount;       // 0x54, how many particles
    float boxSize;               // 0x58, the box's side, twice the size given
    float pointSize;                 // 0x5C, a hundred times it goes in vertex constant 6's w
    float opacity;               // 0x60, pixel constant 0's alpha
    float driftSpeed;            // 0x64, the speed
    int32_t blendMode;           // 0x68, picks the blend states: 0, 1 or else
    int32_t unk6C;               // 0x6C
    Particle* particles;         // 0x70
    Values slotValues[2]{};      // 0x74, per viewport slot
};

// Bucket 6's world object (vtable 0x82001998), 0xA0 bytes on the Xbox: "butterfly" pairs of wings that fly in from
// behind the camera to points ahead of it a few times, then climb away.
class ButterfliesEffect final : public LinkedWorldObject
{
public:
    ButterfliesEffect(GameWorld* world, const AssetId* texture, int32_t count, float size, float minWait,
                  float maxWait);                                       // 0x82499948
    ~ButterfliesEffect() override;                                      // 0x82499AC0
    int32_t Update(float frameTime, int32_t index) override;               // 0x82236A90
    void BeginDraw(const RenderFrameMessage* message) override;               // 0x82499B28
    void Draw(const RenderFrameMessage* message, int32_t slot) override; // 0x82499C58
    void QueryWorld() override;                                                // 0x8225A160

    struct Particle
    {
        Vec4 position;         // 0x00, its place
        float pitch;           // 0x10, its pitch
        float yaw;             // 0x14, its yaw
        float roll;            // 0x18, its roll, always 0
        float targetPitch;     // 0x1C, the pitch it turns to
        float targetYaw;       // 0x20, the yaw it turns to
        float targetRoll;      // 0x24, the roll it turns to
        float wingPhase;       // 0x28, the wing beat, 0 to 1
        float headingTimeLeft; // 0x2C, seconds until it picks a new heading
    };

    Vec4 destination;             // 0x50, the point they fly to
    Particle* butterflies;        // 0x60, one block for these and both copies
    Particle* slotButterflies[2]; // 0x64, per viewport slot, the particles as Update left them
    TextureAsset* wingTexture;    // 0x6C
    int32_t butterflyCount;       // 0x70, how many
    float butterflyScale;         // 0x74, a tenth of the size given: their scale
    float waitTimeLeft;           // 0x78, seconds before they come
    float destinationTimeLeft;    // 0x7C, seconds before the next point
    int32_t destinationsLeft;     // 0x80, points left to fly to
    int32_t state;                // 0x84, 0 waiting, 1 coming, 2 flying about, 3 gone
    float waitMin;                // 0x88, the least wait
    float waitMax;                // 0x8C, the most wait
    int32_t isDrawn[2];           // 0x90, per viewport slot, set to draw them
};
void ButterfliesEffect_StepButterfly(ButterfliesEffect::Particle* particle, float frameTime); // 0x822049A0
void ButterfliesEffect_PlaceButterflies(ButterfliesEffect* effect, const Vec4& start); // 0x8249A428
void ButterfliesEffect_PickPointAhead(Vec4* point);                                  // 0x8249A648
bool WorldBounds_DropPointToGround(const WorldBounds* box, Vec4* point); // 0x8225A048

// Effect type 16's world object (vtable 0x82113DA4), 0x3EA0 bytes on the Xbox: four "windsucktexture" funnels of 110
// streaks each from center along axis, widening from one radius to another and turning in or out.
class WindFunnelEffect final : public LinkedWorldObject
{
public:
    WindFunnelEffect(GameWorld* world, const Vec4* centre, const Vec4* direction, float length,
                  float startRadius, float endRadius);                  // 0x82314F50
    ~WindFunnelEffect() override; // 0x823152A0, the deleting form of 0x823152F8
    int32_t Update(float frameTime, int32_t index) override;               // 0x82315350
    void BeginDraw(const RenderFrameMessage* message) override;               // 0x82315488
    void Draw(const RenderFrameMessage* message, int32_t slot) override; // 0x82315610

    static constexpr int kFunnels = 4;
    static constexpr int kStreaks = 110;

    // A streak: the sine and cosine of its two edges' angles round the axis, its spread and its phase along the axis.
    struct Streak
    {
        float firstSine;     // 0x00, sine of the first edge
        float firstCosine;   // 0x04, cosine
        float secondSine;    // 0x08, sine of the second edge, a radian on
        float secondCosine;  // 0x0C, cosine
        float wideningShare; // 0x10, 0.5 to 1, how far it follows the widening
        float phase;         // 0x14, 0 to 1 along the axis, wrapping
        uint32_t colour;     // 0x18, a grey of 130 to 255 with no alpha
    };
    struct Funnel
    {
        Streak streaks[kStreaks]; // 0x000
        float phaseSpeed;         // 0xC08, the phase speed, from 125 to 23 over the length plus 30
        float streakLength;       // 0xC0C, how far past a streak's phase its far end's widening is taken, 0.2 to 0.3
        float radiusScale;        // 0xC10, the start radius's scale, 0.5 to 1
    };
    // What Update last saw for a viewport slot.
    struct Values
    {
        float streakPhases[kFunnels][kStreaks]; // 0x000, the streaks' phases
        float fade;                             // 0x6E0
    };

    Vec4 axis;                   // 0x50, the axis
    TextureAsset* streakTexture; // 0x60, held three world steps more once it's gone
    float funnelLength;          // 0x64, the length
    float nearRadius;            // 0x68, the start radius
    float widening;              // 0x6C, the root of the end radius over the start less one
    int32_t stopMode;            // 0x70, 1 to fade out over fade's seconds, 2 to end now
    int32_t blowsOut;            // 0x74, set for the streaks to run out, else they run in
    float fade;                  // 0x78, the fade
    float fadeOutTime;           // 0x7C, over 0 the seconds a fade out takes, else it fades in over one
    Funnel funnels[kFunnels]; // 0x80
    Values slotValues[2]{};   // 0x30D0, per viewport slot
};

// Effect type 19's world object (vtable 0x82113DDC), 0x1BA0 bytes on the Xbox: "electricbolt" bolts from up to 12 of
// an entity's "zapper" points to the middle of another's box, which fade once told to stop.
class ZapperEffect final : public LinkedWorldObject
{
public:
    ZapperEffect(GameWorld* world, Entity* from, Entity* to);  // 0x82316C18
    ~ZapperEffect() override; // 0x82316DE8, the deleting form of 0x82316E40
    int32_t Update(float frameTime, int32_t index) override;               // 0x82316E98
    void BeginDraw(const RenderFrameMessage* message) override;               // 0x82317178
    void Draw(const RenderFrameMessage* message, int32_t slot) override; // 0x823172C0
    void HandleMessage(void* message) override;                                   // 0x82317530

    static constexpr int kBolts = 12;
    static constexpr int kBoltPoints = 12;

    // A bolt: its "zapper" point, then the points stepping to the target, jittered most in the middle.
    struct Bolt
    {
        Vec4 points[kBoltPoints]; // 0x00
    };
    // What Update last saw for a viewport slot.
    struct Values
    {
        Bolt bolts[kBolts];  // 0x000
        float textureScroll; // 0x900, a random texture scroll, 0 on a still frame
        float fade;          // 0x904
        uint8_t unk908[8];
    };

    Bolt bolts[kBolts]; // 0x50
    Vec4 targetCentre;  // 0x950, the middle of toEntity's box
    Entity* fromEntity; // 0x960, the entity the bolts come from, null once it's gone
    Entity* toEntity;   // 0x964, the entity they go to, null once it's gone
    int32_t boltCount;  // 0x968, how many "zapper" points were found
    TextureAsset* boltTexture; // 0x96C, held three world steps more once it's gone
    float fade;        // 0x970, the fade, falling 2 a second once isStopped is set
    uint8_t isStopped; // 0x974, set by objMsgId_Effect_StopZapper
    uint8_t unk975[0xB];
    Values slotValues[2]{};  // 0x980, per viewport slot
};

// Effect type 10's world object (vtable 0x82001814), 0x590 bytes on the Xbox: a cylinder (kind 0), box (1) or
// polygon (2) of scrolling walls in its texture with a "selectradial" rim, from depthBelowBase under the base up.
class RegionWalls final : public LinkedWorldObject
{
public:
    RegionWalls(GameWorld* world, const AssetId* texture, float depth, int32_t kind, const Vec4& colour,
                  const Vec4& rimColour);                               // 0x8230AF18
    ~RegionWalls() override; // 0x8230B098, the deleting form of 0x8230B0F0
    int32_t Update(float frameTime, int32_t index) override;               // 0x821B6460
    void BeginDraw(const RenderFrameMessage*) override {}
    void Draw(const RenderFrameMessage* message, int32_t slot) override; // 0x8230B160

    // What Update last saw for an index, which Draw draws with.
    struct Values
    {
        Vec4 position;           // 0x00, center, where it stands
        Vec4 rotation;           // 0x10
        uint8_t drawsInSlot[2];  // 0x20, drawsInFirstSlot and drawsInSecondSlot: per viewport slot, whether it's drawn
        float cylinderRadius;    // 0x24
        float wallHeight;        // 0x28
        float flickeredAlpha;    // 0x2C
        float textureScrolls[4]; // 0x30
        Vec4 boxSize;            // 0x40
        float boxYaw;            // 0x50
    };

    Vec4 rotation;           // 0x50, (0, 0, 0, 1): the cylinder's rotation
    Vec4 polygonCorners[64]; // 0x60, a polygon's corners at its base height
    Vec4 wallColour;         // 0x460, the walls' colour; its alpha is flickeredAlpha
    Vec4 topRimColour;       // 0x470, the rim's colour
    Vec4 boxSize;            // 0x480, a box's half sizes, with its full height in y
    float boxYaw;            // 0x490, a box's yaw
    int32_t cornerCount;     // 0x494, the polygon's corner count
    float cylinderRadius;    // 0x498, the radius
    float wallHeight;        // 0x49C, the height
    float alpha;             // 0x4A0, the alpha; 0.65 for the region textures
    float flickeredAlpha;    // 0x4A4, alpha flickered by 0.9 to 1.1 each step
    TextureAsset* wallTexture; // 0x4A8, the walls' texture, held three world steps more once it's gone
    TextureAsset* rimTexture;  // 0x4AC, "selectradial", likewise
    float depthBelowBase;      // 0x4B0, how far the walls reach below the base
    float textureScrolls[4];   // 0x4B4, texture scrolls, kept within one
    int32_t shapeKind;         // 0x4C4, the kind
    uint8_t drawsInFirstSlot;  // 0x4C8, set to draw it in viewport slot 0; the region textures set both
    uint8_t drawsInSecondSlot; // 0x4C9, likewise for slot 1
    uint8_t isStopped;         // 0x4CA, the objectives set it when they let a region texture go
    Values slotValues[2]{};    // 0x4D0, per index
};
// The two passes Draw draws per shown viewport slot: the walls, then the rim per screen tile and the top.
struct DrawContext;
struct D3DDevice;
void RegionWalls_DrawWallsAndRim(const RegionWalls* effect, DrawContext* context, int32_t slot); // 0x8230B6F0
void RegionWalls_DrawWalls(const RegionWalls* effect, D3DDevice* device,
                                       int32_t slot); // 0x8230BA60, the walls
void RegionWalls_DrawRimBand(const RegionWalls* effect, D3DDevice* device, int32_t slot, float bottom,
                                       float top); // 0x8230BE50, a band of the rim

// A model ModelDrawEntries_Draw draws, 96 bytes on the Xbox.
struct ModelDrawEntry
{
    Matrix44 transform;      // 0x00, where it's drawn
    ModelInstance* model; // 0x40
    int32_t bone;       // 0x44, -1
    float tintPulse;        // 0x48
    int32_t valueIndex; // 0x4C, a value of the model's objectValues set for the draw, -1 for none
    int32_t indexValue; // 0x50, what it's set to
    uint8_t unk54[0xC];
};
struct D3DVertexBuffer;
// Draws each entry's model at its matrix; with a buffer, an entry with a bone only draws through that bone's matrix.
// Flags: 1 draws modes 1 and 128, 2 modes 16 and 8, else 4 and 8; 8 starts the levels at 6.
void ModelDrawEntries_Draw(ModelDrawEntry* entries, int32_t count, const RenderFrameMessage* message,
                          const Matrix44& view, uint32_t flags, D3DVertexBuffer* buffer, uint32_t size,
                          int32_t unk); // 0x824A0910
void ModelInstance_DrawInTwoModes(ModelInstance* model, const RenderFrameMessage* message, const Matrix44& view,
                            const Matrix44& world, uint32_t flags, float value, int32_t unk, int32_t index,
                            int32_t indexValue); // 0x824A14C8
void ModelDrawEntry_DrawSingleBone(const ModelDrawEntry* entry, const RenderFrameMessage* message,
                                 D3DVertexBuffer* buffer, uint32_t size, const Matrix44& view, uint32_t flags,
                                 int32_t unk); // 0x824A16F0

struct D3DTexture;

// Effect type 4's world object (vtable 0x82113A8C), 0x9690 bytes on the Xbox: the entity, drawn into a texture, rises
// away as a 28 by 28 grid of squares while hidden; GenerateDone goes to it once it's gone.
class EntityGenerateEffect final : public LinkedWorldObject
{
public:
    // Either entity may be null; the texture is size by size, and rise is how far a square climbs.
    EntityGenerateEffect(GameWorld* world, Entity* target, Entity* vehicle, float spread, float window, float wait,
                  int32_t size, float rise, int32_t centred); // 0x823062A0
    ~EntityGenerateEffect() override; // 0x82306470, the deleting form of 0x823064C8
    int32_t Update(float frameTime, int32_t index) override;       // 0x82306588
    void PrepareDraw(const RenderFrameMessage* message, int32_t slot) override; // 0x823067C0
    void BeginDraw(const RenderFrameMessage* message) override;       // 0x82306848
    void Draw(const RenderFrameMessage* message, int32_t slot) override; // 0x823069A8
    void HandleMessage(void* message) override;                           // 0x82307000

    // What Update hands its viewport slot's drawing, 0x44E0 bytes on the Xbox.
    struct Values
    {
        float squareTimes[784];          // 0x0000
        ModelDrawEntry drawnModels[150]; // 0xC40, the models drawn into the texture
        Vec4 frameCentre;                // 0x4480, the frame's middle
        Vec4 frameAcross;                // 0x4490, its half width across
        Vec4 frameUp;                    // 0x44A0, its half height up
        Vec4 entityCentre;               // 0x44B0, the entity's middle
        float entityRadius;              // 0x44C0, its radius
        int32_t drawnModelCount;         // 0x44C4, drawnModels's count
        float partLeft;                  // 0x44C8
        float elapsedTime;               // 0x44CC
        int32_t goingCount;              // 0x44D0
        int32_t areTimesMade;            // 0x44D4
        uint8_t unk44D8[8];
    };

    float squareTimes[784];    // 0x50, each square's time to go, row by row
    D3DTexture* entityTexture; // 0xC90, what the entity is drawn into
    float elapsedTime;         // 0xC94, the time since it started
    int32_t isTextureDrawn;    // 0xC98, set once drawn into entityTexture
    int32_t isDone;            // 0xC9C, set once every square has gone
    Entity* madeEntity;        // 0xCA0, the entity
    Entity* madeVehicle;       // 0xCA4, the vehicle, drawn by its blocks
    int32_t goingCount;        // 0xCA8, the squares going now
    float partLeft;            // 0xCAC, the part of duration left
    float duration;            // 0xCB0, how long it takes
    float squareDuration;      // 0xCB4, how long a square takes
    float waitTimeLeft;        // 0xCB8, the wait before starting
    int32_t areTimesMade;      // 0xCBC, set once squareTimes is made
    float rowSpread;           // 0xCC0, the spread of the rows' starts
    int32_t isEntityInScene;   // 0xCC4, set while the entity is in the scene
    int32_t centresOnBone;     // 0xCC8, centres on the bone's origin
    float riseHeight;          // 0xCCC, how far a square rises
    Values slotValues[2]{};    // 0xCD0, per viewport slot; clear, as it's drawn while it waits to start
};

// Gives each square its time to go from the entity's size, rows further up later by spread.
void EntityGenerateEffect_InitParticleDelays(EntityGenerateEffect* effect, Entity* entity, float spread); // 0x82307138
// The entity's middle and radius: its sphereCentre through its first bone's scale, or its own when it has none.
void Entity_GetDrawSphere(Entity* entity, Vec4* middle, float* radius);           // 0x82219D80
// Likewise, but centred on its first bone's origin.
void Entity_GetBoneCentredSphere(Entity* entity, Vec4* middle, float* radius);  // 0x8229E238
// Entity_GetDrawSphere's for an entity with bit 0x200000 of drawFlags: sphereCentre turned by its first bone;
// no radiusScale.
void Entity_GetBoneTurnedSphere(Entity* entity, Vec4* middle, float* radius);    // 0x8229E380
// Fills up to max entries with the vehicle's block models, through the transform when given.
int32_t ModelDrawEntries_FillFromVehicle(ModelDrawEntry* entries, Entity* vehicle, int32_t max, float value,
                             const Matrix44* transform); // 0x824A0A38
// The world frame that bounds the sphere on screen: its middle, then its half width and half height.
void DrawContext_GetSphereFrame(float radius, float minRadius, DrawContext* context, Vec4* frame,
                                 const Vec4& middle); // 0x824A1230
// Effect type 3's world object (vtable 0x82113A04), 0x27150 bytes on the Xbox: the entity, drawn into a texture,
// breaks into a 40 by 40 grid of squares that spin away upwards, or that swirl off towards a target.
class EntityBreakUpEffect final : public LinkedWorldObject
{
public:
    // Either entity may be null; remove takes the entity out each frame, else leavesEntityShown 0 hides it once.
    // With a target the squares are pulled there; done calls the callback with its argument.
    EntityBreakUpEffect(GameWorld* world, Entity* entity, int32_t remove, int32_t leavesEntityShown, Entity* vehicle,
                  const Vec4* target, void (*callback)(void*), void* callbackArg); // 0x82301FD0
    ~EntityBreakUpEffect() override; // 0x823027A0, the deleting form of 0x823027F8
    int32_t Update(float frameTime, int32_t index) override;               // 0x82302888
    void PrepareDraw(const RenderFrameMessage* message, int32_t slot) override; // 0x82302D28
    void BeginDraw(const RenderFrameMessage* message) override;               // 0x82302DE8
    void Draw(const RenderFrameMessage* message, int32_t slot) override; // 0x82302F40
    void HandleMessage(void* message) override;                                   // 0x82303730

    // A square, 32 bytes on the Xbox.
    struct Particle
    {
        Vec4 position;      // 0x00, where it is
        float circleRadius; // 0x10, how far it circles from the middle
        float pitch;        // 0x14, an angle Vector3_MoveAlongAngles takes
        float yaw;          // 0x18, and its other
        int32_t isAlive;    // 0x1C, set while it's alive
    };
    // What Update hands its viewport slot's drawing, 0xC820 bytes on the Xbox.
    struct Values
    {
        Particle particles[1600]; // 0x0000
        Vec4 position;            // 0xC800, center's copy
        int32_t aliveCount;       // 0xC810
        uint8_t unkC814[0xC];
    };

    D3DTexture* entityTexture; // 0x50, what the entity is drawn into
    float deathHeight;         // 0x54, the height a square dies above; 0 while pulled
    uint8_t unk58[8];
    Particle particles[1600]; // 0x60, row by row
    Vec4 moveVelocity;        // 0xC860, how fast center moves
    ModelDrawEntry drawnModels[64]; // 0xC870, the models drawn into entityTexture
    int32_t drawnModelCount;     // 0xE070, drawnModels's count
    uint8_t unkE074[0xC];
    Vec4 drawnFrame[3];     // 0xE080, the frame drawn into entityTexture: its middle, half width and half height
    Vec4 entityCentre;      // 0xE0B0, the entity's middle
    float entityRadius;     // 0xE0C0, its radius
    float elapsedTime;      // 0xE0C4, the time since it was drawn
    Entity* brokenEntity;   // 0xE0C8, the entity
    Entity* brokenVehicle;  // 0xE0CC, the vehicle, drawn by its blocks
    int32_t removesEntity;  // 0xE0D0, takes the entity out each frame
    uint8_t isTextureDrawn; // 0xE0D4, set once drawn into entityTexture
    uint8_t areSquaresMade; // 0xE0D5, set once the squares are made
    uint8_t hidesEntity;    // 0xE0D6, raises the entity's hiddenCount once when set
    uint8_t unkE0D7[9];
    Vec4 targetRotation;        // 0xE0E0, the turn towards the target
    uint8_t unkE0F0[4];
    uint8_t isPulled;     // 0xE0F4, set while pulled towards a target
    uint8_t unkE0F5[3];
    int32_t aliveCount;     // 0xE0F8, the squares alive
    void (*doneCallback)(void*); // 0xE0FC, called once it's done
    void* doneCallbackArg;       // 0xE100, its argument; cleared when it's removed from the scene
    uint8_t unkE104[0xC];
    Values slotValues[2]{}; // 0xE110, per viewport slot
};

// Lays the squares over the frame drawn into the texture, with random angles and distances.
void EntityBreakUpEffect_InitParticles(EntityBreakUpEffect* effect); // 0x82303548

// Draws the entries into the texture through the frame's off axis projection, then resolves it.
int32_t ModelDrawEntries_DrawToTexture(ModelDrawEntry* entries, int32_t count, const Vec4* frame,
                           const RenderFrameMessage* message, D3DTexture* texture, uint32_t flags,
                           int32_t keepTargets, D3DVertexBuffer* buffer, uint32_t size); // 0x824A0228

// A score digit that bobs over a spot facing the camera, then goes (vtable 0x82113D5C), 0x120 bytes on the Xbox.
class ScorePopupEffect final : public LinkedWorldObject
{
public:
    ScorePopupEffect(GameWorld* world, ModelInstance* model, const Vec4& position);
    ~ScorePopupEffect() override;                         // 0x82314770
    int32_t Update(float frameTime, int32_t index) override; // 0x823147C8
    void BeginDraw(const RenderFrameMessage*) override {}
    void Draw(const RenderFrameMessage* message, int32_t slot) override; // 0x82314A88

    ModelInstance* digitModel;     // 0x50, the digit
    int32_t unk54;                 // 0x54
    float timeLeft;                // 0x58, the time left
    float digitScale;              // 0x5C, its scale
    ModelDrawEntry slotEntries[2]; // 0x60, per viewport slot
};

struct D3DSurface;

// Effect type 24's world object (vtable 0x820018F0), 0x320 bytes on the Xbox: a hologram of an entity's model, a
// texture or up to three digit models, drawn into a 128x128 target and shown over its point under a ray.
class HologramEffect final : public LinkedWorldObject
{
public:
    HologramEffect(GameWorld* world, Entity* object, const AssetId* texture, ModelInstance* first,
                  ModelInstance* second, ModelInstance* third, float range, float nearDistance, float farDistance, float nearSize,
                  float farSize, const Vec4& position, int32_t endsWithEntity, int32_t isLightened, int32_t number); // 0x823091C0
    ~HologramEffect() override; // 0x82309848, the deleting form of 0x823098A0
    int32_t Update(float frameTime, int32_t index) override;               // 0x82223248
    void PrepareDraw(const RenderFrameMessage* message, int32_t slot) override; // the first part of Draw's
    void BeginDraw(const RenderFrameMessage*) override {}
    void Draw(const RenderFrameMessage* message, int32_t slot) override; // 0x82309968
    void HandleMessage(void* message) override;                                   // 0x8230AC10

    // What Update last saw for a viewport slot, 0xE0 bytes on the Xbox.
    struct Values
    {
        ModelDrawEntry modelEntry; // 0x00, the entity's model, at the identity
        int32_t modelCount;        // 0x60, set when modelEntry holds the model
        uint8_t unk64[0xC];
        Vec4 position;   // 0x70, center
        Vec4 flicker;    // 0x80, firstFlicker to fallingScroll
        int32_t isShown; // 0x90, shown: wantsShown set and no cutscene playing
        uint8_t unk94[0xC];
        Matrix44 modelView; // 0xA0, moved by how far the bone has gone from startBonePosition
    };

    D3DSurface* colourTarget;      // 0x50, the 128x128 colour target
    uint8_t unk54[4];
    D3DSurface* depthTarget;      // 0x58, its depth target
    uint8_t unk5C[4];
    Entity* shownEntity;        // 0x60, the entity shown and followed, null once it's removed
    TextureAsset* shownTexture; // 0x64, the texture shown in place of a model
    TextureAsset* linesTexture; // 0x68, "hologramLines"
    TextureAsset* maskTexture;  // 0x6C, "hologramMask"
    TextureAsset* raysTexture;  // 0x70, "hologramRays"
    ModelInstance* firstModel;  // 0x74, digit models drawn left to right
    ModelInstance* secondModel; // 0x78
    ModelInstance* thirdModel;  // 0x7C
    Matrix44 modelProjection;   // 0x80, the model's projection
    Matrix44 modelView;         // 0xC0, the model's view
    float nearDistance;         // 0x100, where it fades in from the camera, over half as far again
    float farDistance;          // 0x104, Math_Remap's input range for its size,
    float nearSize;             // 0x108, and the output range
    float farSize;              // 0x10C
    float firstFlicker;         // 0x110, a flicker Update picks each moving frame
    float secondFlicker;        // 0x114, likewise
    float risingScroll;         // 0x118, rises 0.3 a second
    float fallingScroll;        // 0x11C, falls 0.17 a second
    float fadeOutRange;         // 0x120, the range it fades out to over its last fifth; 0 for none
    int32_t isStopped;          // 0x124, done; HudIndicators_ClearPlayer sets it
    int32_t endsWithEntity;     // 0x128, joined into isStopped once the entity is removed
    int32_t wantsShown;         // 0x12C, shown; recorded with event 114 when it changes
    int32_t isLightened;        // 0x130, lightens pixel constants 0 and 1
    uint8_t unk134[0xC];
    Vec4 startBonePosition;  // 0x140, the entity's bone 4 when made
    int32_t hasBonePosition; // 0x150, set when startBonePosition is
    uint8_t unk154[0xC];
    Values slotValues[2]{};     // 0x160, per viewport slot

    // Not the Xbox's: what PrepareDraw draws for Draw to show.
    D3DTexture* pictureTexture = nullptr;
    bool isPictureDrawn[2] = {};
};
// Draws the digit model at x, y scaled: in black nudged across, down and in by a fiftieth of the scale, then lit.
void HologramEffect_DrawModelWithShadow(ModelInstance* model, const RenderFrameMessage* message, float x, float y,
                              float scale); // 0x8230AC58
// Fills the entry from the entity's model and transform with the value; false when the entity has no model.
bool ModelDrawEntry_FillFromEntity(ModelDrawEntry* entry, Entity* entity, float value); // 0x82244D38

// Sets parameter 5 on each of the model's effects with the name, clearing their isActive; nothing without an effect
// manager.
void ModelEffects_StopByName(GameWorld* world, ModelInstance* model, const char* name); // 0x823A8E90

struct Effect;

// Effect type 11's world object (vtable 0x82124CE4), 0xD60 bytes on the Xbox: up to 25 "fxEffectFrozenCrystalModel"
// crystals grown over a vehicle's blocks or up an entity, which shrink or shatter as its time runs out.
class FxEffectFrozen final : public LinkedWorldObject
{
public:
    // The vehicle's crystals grow outward from at, in its space; the entity's start at its feet.
    FxEffectFrozen(GameWorld* world, Entity* vehicle, float duration, const Vec4& at); // 0x8249A728
    FxEffectFrozen(GameWorld* world, Entity* entity, float duration);                  // 0x8249A940
    ~FxEffectFrozen() override;                                                                 // 0x8249AA70
    int32_t Update(float frameTime, int32_t index) override;               // 0x8249AAD8
    void BeginDraw(const RenderFrameMessage* message) override;               // 0x8249ADE8
    void Draw(const RenderFrameMessage* message, int32_t slot) override; // 0x8249AE78
    void HandleMessage(void* message) override;                                   // 0x8249B3D0

    // A crystal, 0x30 bytes on the Xbox.
    struct Crystal
    {
        Vec4 position;     // 0x00, where it sits, in the followed entity's space
        float angles[3];   // 0x10, its angles: x, y and z
        float fullSize;    // 0x1C, its full size
        float growDelay;   // 0x20, the delay before it grows, in doubled time
        float currentSize; // 0x24, its size now
        int32_t isWhole;   // 0x28, set until it shatters
        uint8_t unk2C[4];
    };
    // What Update last saw of a crystal for a viewport slot, 8 bytes on the Xbox.
    struct Shown
    {
        int32_t isWhole; // 0x00
        float size;      // 0x04, currentSize
    };

    Crystal crystals[25];      // 0x50, crystalCount of them in use
    AssetId shatterEffects[3]; // 0x500, "fxEffectFrozenShatter" to "fxEffectFrozenShatter3"
    uint8_t unk50C[4];
    Matrix44 followedTransform;  // 0x510, the followed entity's transform
    Vec4 particleShape;          // 0x550, the particles' parameter 15: half the vehicle's reach, its height, half reach
    Entity* frozenVehicle;       // 0x560, the vehicle, null once it's removed
    Entity* frozenEntity;        // 0x564, the entity, likewise
    float timeLeft;              // 0x568, the time left
    float elapsedTime;           // 0x56C, the time so far
    ModelInstance* crystalModel; // 0x570, "fxEffectFrozenCrystalModel"
    int32_t crystalCount;        // 0x574, the crystals
    uint8_t endsWithTime;        // 0x578, a vehicle sets it as it thaws: ends it once the time runs out
    uint8_t unk579[3];
    Effect* particleEffects[2]; // 0x57C, "fxEffectFrozenParticles" and "fxEffectFrozenParticles2"
    Shown slotCrystals[2][25];  // 0x584, per viewport slot
    uint8_t unk714[0xC];
    Matrix44 crystalTransforms[25];     // 0x720, each crystal's world matrix Draw last drew it with
};
void FxEffectFrozen_SpawnParticles(FxEffectFrozen* effect); // 0x8249BB80
// Places the crystals: on a vehicle, one on up to 25 blocks whose freeze properties answer 0, delayed by distance
// from at; on an entity, five up its height. Then finds the shatter effects.
void FxEffectFrozen_PlaceCrystals(FxEffectFrozen* effect, const Vec4& at, float duration); // 0x8249B410

// The region textures: an effect type 10 shaped like the level shape, kind 0 a cylinder, 1 a box, 2 a polygon.
struct LevelShape;
void RegionWalls_SetBox(RegionWalls* effect, const Vec4& centre, const Vec4& halfSize,
                                           float yaw); // 0x8230C1D8, sits a box on the centre's floor
RegionWalls* RegionWalls_CreateCylinder(GameWorld* world, const LevelShape* region, const AssetId* asset,
                                            const Vec4& wallColour, const Vec4& rimColour); // 0x823AC840
RegionWalls* RegionWalls_CreateBox(GameWorld* world, const LevelShape* region,
                                                     const AssetId* asset, const Vec4& wallColour,
                                                     const Vec4& rimColour); // 0x823AC938
RegionWalls* RegionWalls_CreatePolygon(GameWorld* world, const LevelShape* region,
                                                     const AssetId* asset, const Vec4& wallColour,
                                                     const Vec4& rimColour); // 0x823ACA20
// Null without the "regiontexture" named asset.
RegionWalls* RegionWalls_CreateForShape(GameWorld* world, LevelShape* region); // 0x82543450

// The particle draw state: the textures last bound to samplers 2 and 0, and whether the shaders are set.
extern const TextureAsset* g_boundPerturbSecondTexture;
extern const TextureAsset* g_boundPerturbTexture;
extern int32_t g_perturbShadersBound;

struct D3DDevice;
struct D3DViewport;
void CalloutSpriteEffect_ResolveAndSetRenderState(D3DDevice* device, int32_t skipsFrameCopy,
                                            const D3DViewport* viewport); // 0x8230C608

// A particle quad's vertex, kPositionTextureColourX2Elements's layout: 28 bytes.
struct ParticleVertex
{
    float x, y, z;
    float u, v;
    uint32_t color;  // 0x14
    uint32_t color2; // 0x18
};
static_assert(sizeof(ParticleVertex) == 0x1C);

extern ParticleVertex g_unitQuadVertices[4]; // a unit quad round the origin, coloured before each draw

uint32_t Color_PackFloat4ToU32(const float* color); // 0x8232BBD8, each value's whole part as a byte, first at the top
void ViewportView_SetTransformConstants(D3DDevice* device, const Matrix44* world, uint32_t slot); // 0x822DFE68
void CalloutSpriteEffect_DrawQuadUP(D3DDevice* device, const ParticleVertex* vertices);  // 0x8230E070
bool ParticleEmitter_BeginTileQuads(D3DDevice* device, uint32_t vertexCount, uint32_t tile,
                                       ParticleVertex** cursor); // 0x8230D380
void ParticleVertex_PutStreakQuad(ParticleVertex** cursor, uint32_t color, uint32_t color2, float size, float aspect,
                                 const Vec4& position, const Vec4& velocity, const Vec4& eye); // 0x8230D530
void ParticleVertex_PutFacingQuad(ParticleVertex** cursor, uint32_t color, uint32_t color2, float size, float aspect,
                                 const Vec4& position, const Vec4& eye); // 0x8230D770
void ParticleEmitter_DrawTurnedQuad(D3DDevice* device, const Vec4& position, const float* angles, uint32_t color,
                                       uint32_t color2, uint32_t slot, float size); // 0x8230DA20
void ParticleEmitter_DrawPerturb(ParticleEmitter* emitter, D3DDevice* device, uint32_t slot); // 0x82328768

// "perturb" or, on a screen, "perturbscreenspace", with tex on sampler 0 and tex2 on 2; rebinds only what changed.
void CalloutSpriteEffect_SetTexturesAndShaders(D3DDevice* device, const TextureAsset* texture, const TextureAsset* texture2,
                                         bool screen); // 0x8230E270
void CalloutSpriteEffect_DrawStreakQuad(D3DDevice* device, uint32_t color, uint32_t color2, float size, float aspect,
                              const Vec4& position, const Vec4& velocity, const Vec4& eye); // 0x8230D728
void CalloutSpriteEffect_DrawFacingQuad(D3DDevice* device, uint32_t color, uint32_t color2, float size, float aspect,
                                       const Vec4& position, const Vec4& eye); // 0x8230D9D8
extern ParticleVertex g_groundQuadVertices[4]; // a unit quad flat on the ground, coloured before each draw

struct Profile;

// A single sprite (vtable 0x82113B44, 0x110 bytes on the Xbox) that grows, falls and fades over its life; avatar
// callout kind 11 makes them. Bucket 27 with flag 1, else 13.
class CalloutSpriteEffect final : public LinkedWorldObject
{
public:
    CalloutSpriteEffect(GameWorld* world, uint32_t flags, const Vec4* position, const TextureAsset* texture,
                  const TextureAsset* texture2, float pixelConstant, float size, float growth, float life,
                  float fadeStart, float gravity, float aspect, uint32_t colour,
                  uint32_t colour2); // 0x8230C2C0
    ~CalloutSpriteEffect() override;                                    // 0x8230C3F0; 0x8230C398 is its deleting form
    int32_t Update(float frameTime, int32_t index) override;               // 0x8230C468
    void BeginDraw(const RenderFrameMessage* message) override;               // 0x8230C918
    void Draw(const RenderFrameMessage* message, int32_t slot) override; // 0x8230C938, CalloutSpriteEffect_Draw
    void HandleMessage(void* message) override;                                   // 0x8230C5E0

    // What Update last saw for a viewport slot, 0x30 bytes on the Xbox.
    struct Values
    {
        Vec4 position;     // 0x00, center
        Vec4 velocity;     // 0x10
        float elapsedTime; // 0x20
        float size;        // 0x24, currentSize
        uint32_t colour;   // 0x28, currentColour
        uint8_t unk2C[4];
    };

    Vec4 velocity;        // 0x50, the velocity; verticalAcceleration pulls its y
    Values slotValues[2]{}; // 0x60, per viewport slot
    uint32_t spriteFlags; // 0xC0, flags: 2 on the screen, 4 facing the eye, 8 a streak along velocity
    const TextureAsset* spriteTexture; // 0xC4, released by the destructor
    const TextureAsset* secondTexture; // 0xC8, likewise; optional
    uint32_t currentColour;     // 0xCC, the colour, alpha in the top byte
    uint32_t secondColour;      // 0xD0, secondTexture's colour
    float verticalAcceleration; // 0xD4, the gravity
    float pixelConstantX;       // 0xD8, pixel constant 0's x
    float lifetime;             // 0xDC, the life
    float fadeStartTime;        // 0xE0, when it starts to fade: lifetime times the fade start
    float elapsedTime;          // 0xE4, the time so far
    float currentSize;          // 0xE8, the size; done once it reaches 0
    float growthRate;           // 0xEC, the growth, times startSize a second
    float startSize;            // 0xF0, the first size
    float aspectRatio;          // 0xF4, the aspect
    float drawDelay;            // 0xF8, Draw skips a slot younger than this
    Entity* followedEntity;     // 0xFC, an entity whose x and z it follows; never set here
    int32_t startAlpha;         // 0x100, the first alpha
    Profile* splitScreenPlayer; // 0x104, a player whose split screen part it's clipped to; never set here
};

// A vertex of a QuadList quad, 0x20 bytes.
struct QuadListVertex
{
    float position[3];     // 0x00, the corner
    uint32_t packedAlong;  // 0x0C, the direction from corner 0 to 1 in 10:11:11 bits
    uint32_t packedAcross; // 0x10, from corner 2 to 1 likewise
    uint32_t packedCorner; // 0x14, bytes: the corner's value * 255 - 128, v's whole part, its 128ths, u (0 or 127)
    float addedTime;       // 0x18, the world clock's time when added
    float duration;        // 0x1C
};

// A QuadList quad's record, 0x50 bytes.
struct QuadListRecord
{
    float addedTime;      // 0x00, the world clock's time when added
    float duration;       // 0x04
    float alongLength;    // 0x08, corner 0 to 1's length
    float acrossLength;   // 0x0C, corner 2 to 1's length
    Vec4 centre;          // 0x10, the centre
    Vec4 alongDirection;  // 0x20, corner 0 to 1's direction
    Vec4 acrossDirection; // 0x30, corner 2 to 1's direction
    Vec4 normal;          // 0x40, the normal
};

struct D3DVertexShader;
struct D3DPixelShader;
struct D3DTexture;

// A ring of quads a vehicle's wheels, footprints and replay event 25 add to; the IDB's DecalBatch functions make
// them. 80 bytes on the Xbox.
struct QuadList
{
    D3DVertexBuffer* vertexBuffer;    // 0x00, the vertices' buffer
    QuadListVertex* vertices;         // 0x04, four per slot, its memory
    D3DVertexShader* vertexShader;    // 0x08
    D3DPixelShader* pixelShader;      // 0x0C
    TextureAsset* textureAsset;       // 0x10, the three textures, each optional
    TextureAsset* secondTextureAsset; // 0x14
    TextureAsset* thirdTextureAsset;  // 0x18
    D3DTexture* texture;              // 0x1C, textureAsset's to thirdTextureAsset's D3D textures
    D3DTexture* secondTexture;        // 0x20
    D3DTexture* thirdTexture;         // 0x24
    uint32_t blendMode;               // 0x28
    QuadListRecord* records;          // 0x2C, one per slot
    uint32_t slotCount;               // 0x30, the slots
    uint32_t nextSlot;                // 0x34, the next slot
    float quadLength;                 // 0x38, twice the last 0x82300560 quad's first half size, 1 at first
    float quadWidth;                  // 0x3C, and its second
    float quadDepth;                      // 0x40, its value
    int32_t kind;                     // 0x44, its kind, which a world's quadLists chain is searched by
    uint8_t isSuspended;              // 0x48, set to stop adding; DecalBatch_RecreateBuffers clears it
    uint8_t unk49[3];
    QuadList* next;         // 0x4C, the next on the world's chain
};

// Writes a quad of four corners into the list's next slot, wrapping; does nothing while isSuspended is set.
int32_t DecalBatch_AddCornerQuad(GameWorld* world, QuadList* list, const Vec4* corners,
                                      const Vec4* values, const float* uvs, float duration); // 0x822FFE58
// Likewise, with the list's half sizes and value, and index the slot it's in; values is one per corner.
int32_t DecalBatch_AddSizedCornerQuad(GameWorld* world, QuadList* list,
                                                             const Vec4* corners, const float* uvs,
                                                             const float* values, float a, float b, float value,
                                                             uint32_t* index); // 0x82300900
// A quad about the point facing normal: half size a along direction x normal and b along normal x that.
int32_t DecalBatch_AddFacingQuadWithUvs(GameWorld* world, QuadList* list, const Vec4* normal,
                                          const Vec4* direction, const Vec4* point, const float* uvs, float a,
                                          float b, float value, float duration); // 0x82300560
// The same without a texture part to pick; only the list's quadLength and quadWidth change with write clear.
int32_t DecalBatch_AddFacingQuad(GameWorld* world, QuadList* list, bool write, const Vec4* normal,
                             const Vec4* direction, const Vec4* point, float a, float b, float duration); // 0x82300200
QuadList* DecalBatch_Create(int32_t kind, uint32_t slots, const AssetId* vertexShader, const AssetId* pixelShader,
                            const AssetId* texture, const AssetId* texture2, const AssetId* texture3); // 0x82300CD8
void DecalBatch_Destroy(QuadList* list);          // 0x82300F48
void DecalBatch_RecreateBuffers(QuadList* list);  // 0x82301020, once isSuspended is set
// Made last on the chain; null when it can't be made.
QuadList* DecalBatch_CreateAppend(QuadList** chain, int32_t kind, uint32_t slots, const AssetId* vertexShader,
                                  const AssetId* pixelShader, const AssetId* texture, const AssetId* texture2,
                                  const AssetId* texture3); // 0x823011D0
