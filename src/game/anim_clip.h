#pragma once

#include <cstddef>
#include <cstdint>

#include "core/asset_id.h"
#include "game/anim_player.h"

// Where an animation is in its clip; offsets are the Xbox's.
struct AnimPlayhead
{
    float time;          // 0x00, its time, 0 to 1
    float previousTime;  // 0x04, the time before the last move
    float speed;         // 0x08, below 0 when it runs backwards
    float timePerSecond; // 0x0C, the time a second moves it, below 0 backwards
    int32_t wrapMode;    // 0x10, at an end: 0 wraps around, 1 stops, 2 turns back
    uint16_t addedKeys; // 0x14, the keys it adds between each two of the clip's
    int16_t laps; // 0x16, the ends the last move crossed, negative below 0
};
static_assert(sizeof(AnimPlayhead) == 0x18);

// An animation asset in its Caff layout; its words are the asset's 32-bit addresses.
struct AnimAsset
{
    uint8_t unk00[0x1C];
    float length;                 // 0x1C, its length
    uint16_t boneCount;           // 0x20, the bone count
    uint16_t keyCount;            // 0x22, the key count
    uint32_t boneBlock;           // 0x24, the bones' AnimBlock
    uint32_t channelBlock;        // 0x28, the channels' AnimBlock
    uint32_t switchBlock;         // 0x2C, the third AnimBlock
    uint32_t rootRecord;          // 0x30, the AnimRootRecord
    uint32_t undoParentScaleBits; // 0x34, a pose takes them
    uint32_t groupProperties[4]; // 0x38, per group its RenderGraphProperties; group 3 names the third block's channels
    uint32_t skeleton;          // 0x48, the Skeleton
    uint32_t depthRemap;        // 0x4C, the depth remap, u16s
    uint16_t valuesPerBone;     // 0x50, the values per bone
    uint16_t floatChannelCount; // 0x52, the float channel count
    uint16_t switchCount;       // 0x54, the third block's count
    uint16_t extraChannelCount; // 0x56, the extra channel count
    uint8_t unk58[4];
    float keyRate;     // 0x5C, the key rate
};

// The root's motion keys; the bytes say which values each key holds.
struct AnimRootRecord
{
    float startPosition[3]; // 0x00, a point Cutscene_StartActorAnim places its actor at
    float angles[4];                // 0x0C, three angles; nothing reads them
    uint8_t translationAnimated[3]; // 0x1C, the translation's x, y and z are animated
    uint8_t rotationAnimated[3];    // 0x1F, the rotation's x, y and z
    uint8_t rotationFlag;           // 0x22, flag 8 of the animated flags
    uint8_t usesQuaternion;         // 0x23, set when the rotation is a quaternion, not angles
    uint32_t keys;                  // 0x24, the keys' floats
    float keyRate;                  // 0x28, the key rate
};

// One of an animation's three blocks: its codec and the header that codec reads.
struct AnimBlock
{
    uint8_t unk00[0x16];
    uint16_t codec;  // 0x16, the codec, an index into kAnimCodecs
    uint32_t header; // 0x18, the codec's header; 0 when the block is empty
};

// The UNCOMPRESSED codecs' header.
struct AnimUncompressedHeader
{
    uint16_t floatsPerKey; // 0x00, the floats per key
    uint16_t unk02;
    uint32_t keys; // 0x04, the keys' floats
};

// The BITSTREAM codecs' header. Each item's values come in groups of 9, a control byte per 3 that are present.
struct AnimBitstreamHeader
{
    uint32_t unk00;
    uint32_t scales;              // 0x04, a scale per value
    uint32_t defaults;            // 0x08, a default per value
    uint32_t controlBytes;        // 0x0C, the control bytes
    uint32_t bases;               // 0x10, the base values, then the keys' bits
    uint32_t widths;              // 0x14, the bit widths
    uint16_t baseBytes;           // 0x18, key k's bits are baseBytes + keyBitsOffset + bytesPerKey * k bytes into bases
    uint16_t keyBitsOffset;       // 0x1A
    uint16_t bytesPerKey;         // 0x1C
    uint16_t valuesPerItem;       // 0x1E, the values per item
    uint16_t cachedFloatsPerItem; // 0x20, the cached floats per item
    uint16_t itemCount;           // 0x22, the item count
    uint16_t keyCount;            // 0x24, the key count
    uint8_t isWide;               // 0x26, set for 32-bit base values and a byte per width, else 16-bit and a nibble
};

// The VARIABLE codecs' header. Each value has a 2-bit kind: 0 default, 1 constant, 2 keyed sparsely, 3 every key.
struct AnimVariableHeader
{
    uint32_t records;       // 0x00, the AnimVariableRecords, one per value of kind 1 to 3 in order
    uint32_t cursorCount;   // 0x04, the scratch words it needs, one per value of kind 2
    uint16_t keyIndexWidth; // 0x08, the key index's width in a kind 2 value's entries
    uint16_t valuesPerItem; // 0x0A, the values per item
    uint32_t defaults;      // 0x0C, a default per value
    uint32_t kindBits[1];   // 0x10, the kinds, two bits per value over every item, low bits first
};

// One stored value: a constant, or packed values scaled from a base.
struct AnimVariableRecord
{
    uint32_t bits;     // 0x00, the bits: per key, or entries of a key index and a value
    float base;        // 0x04, the base, or the constant
    float scale;       // 0x08, the scale
    uint32_t bitWidth; // 0x0C, a value's bit width
};

// The VARIABLE decoder's state, built on the stack for each block; 36 bytes on the Xbox.
struct AnimVariableDecoder
{
    uint32_t itemsAreBones;        // 0x00, 1 when the items are bones
    uint32_t blendsKeys;           // 0x04, 1 blends between keys
    uint32_t itemCount;            // 0x08, the items to decode
    uint32_t floatsPerItem;        // 0x0C, the floats per item out
    float blend;                   // 0x10, the blend
    const uint8_t* inRange;        // 0x14, per item: in range
    const float* outOfRangeFloats; // 0x18, the floats an item out of range takes
    const uint16_t* subset;        // 0x1C, the items to decode
    uint32_t* cursors;             // 0x20, each kind 2 value's bit cursor
};

void AnimClip_VariableDecodeInit(AnimVariableDecoder* decoder);                     // 0x82B6DBB8
void AnimVariableDecoder_SetItemCount(AnimVariableDecoder* decoder, uint32_t count);        // 0x82B6DC28
void AnimClip_VariableDecode(AnimVariableDecoder* decoder, const AnimVariableHeader* header, float* out,
                              const uint32_t* keys); // 0x82B6DC40
void AnimClip_VariablePresence(const AnimVariableDecoder* decoder, const AnimVariableHeader* header,
                               uint8_t* presence, int32_t quat); // 0x82B6DA28
void AnimClip_BlendRotationKeys(float* q, const float* next, float t); // 0x82B6E508, blends a bone's rotation to next
void Quaternion_BlendShortWay(const Vec4* a, const Vec4* b, Vec4* out, float t); // 0x829FBD28

// A clip being sampled: its asset, its pose and where it is. 0xF4 bytes on the Xbox.
struct AnimClip
{
    const AnimAsset* asset;      // 0x00
    Pose ownPose;                // 0x04
    Pose* targetPose;            // 0x94, the pose it writes
    const uint16_t* boneSubset;  // 0x98, the items to decode; nothing sets it
    float* switchValues;         // 0x9C, the third block's floats
    AnimPlayhead playhead;       // 0xA0
    int32_t blendsKeys;          // 0xB8, 0 steps between keys, 1 blends them
    int32_t isMirrored;          // 0xBC, 1 mirrors the pose
    float rootEndTranslation[3]; // 0xC0, the root's translation at the end
    float rootEndRotation[4];    // 0xCC, its rotation there
    uint16_t floatChannelCount;  // 0xDC, the float channel count
    uint16_t extraChannelCount;  // 0xDE, the extra channel count, 16 at most
    uint16_t switchCount;        // 0xE0, the third block's count
    uint16_t valuesPerBone;      // 0xE2, the values per bone
    uint16_t unkE4;
    void* blockScratch[3];          // 0xE8, each block's scratch
};

// One event of an event asset: 16 bytes.
struct AnimEvent
{
    uint16_t id; // 0x00, its id
    uint16_t unk02;
    float startTime; // 0x04, where it starts, 0 to 1
    float endTime;   // 0x08, where it ends
    uint32_t unk0C;
};

struct AnimEventAsset
{
    uint8_t unk00[0x1C];
    uint32_t eventCount; // 0x1C, the event count
    uint32_t events;     // 0x20, the AnimEvents
};

// An event a move crossed: bit 1 its start, 2 inside it, 4 its end.
struct AnimEventRecord
{
    uint32_t eventId;      // 0x00, the event's id
    uint32_t eventIndex;   // 0x04, its index
    uint32_t crossedFlags; // 0x08, the flags
};

// Follows a clip's playhead through an event asset; 0x20 bytes on the Xbox.
struct AnimEventCursor
{
    const AnimEventAsset* asset; // 0x00
    AnimPlayhead playhead;       // 0x04, a copy of the clip's
    uint32_t unk1C;
};

// What a clip node plays from, vtable 0x82166E88: the asset and its events.
class AnimClipSource
{
public:
    virtual uint32_t vf0() { return 0; } // 0x826B9BC8
    virtual void OnEventCrossed(AnimEventCursor*, const AnimEventRecord*, const AnimEvent*) {} // 0x824E3AD0, an event crossed

    const AnimAsset* clipAsset = nullptr;     // 0x04
    const AnimEventAsset* eventAsset = nullptr; // 0x08
};

struct AnimRef;

// Plays a clip into its own pose, vtable 0x82166E70.
class AnimClipNode : public AnimNode
{
public:
    ~AnimClipNode() override;        // 0x82274570; deleting 0x826CA788
    void Advance(float dt) override; // 0x82215318
    void Evaluate() override;        // 0x82209D30

    AnimClipSource* source; // 0x1C
    AnimClip clip;          // 0x20
    AnimEventCursor eventCursor; // 0x114, in use while its asset is set
    Pose clipPose;      // 0x134
    void* scratchBlock; // 0x1C4, scratch it allocated

protected:
    AnimClipNode(AnimClipSource* source, float time, float speed, int32_t mode); // inlined into AnimClipNode_ctor
};

// A playing animation, vtable 0x82001564; Animation_Create makes it with its source and scratch in one block.
class Animation : public AnimClipNode
{
public:
    Animation(AnimClipSource* source, const AnimRef* ref, float time, float speed,
              int32_t mode); // 0x821DB900, AnimClipNode_ctor
    ~Animation() override;   // 0x8226FCF8

    AssetId assetId;   // 0x1C8, its asset's id, 0 without one; a finished check only counts while it's set
    void* loadedAsset; // 0x1CC, the asset
    float unk1D0;      // 0x1D0
};

// What a codec gets to decode a block into out; presence and inRange may be null.
using AnimCodecDecode = void (*)(const AnimClip* clip, float t, const void* header, float* out, uint8_t* presence,
                                 const uint32_t* keys, const uint8_t* inRange, uint16_t count, uint16_t valuesPer,
                                 void* scratch);
using AnimCodecScratchSize = uint32_t (*)(const AnimBlock* block);
using AnimCodecInit = void (*)(void* scratch, const AnimBlock* block);

// The codec table at 0x82D7BC80, 36 bytes an entry on the Xbox.
struct AnimCodec
{
    char name[24];                    // 0x00, its name
    AnimCodecDecode decode;           // 0x18
    AnimCodecScratchSize scratchSize; // 0x1C
    AnimCodecInit initScratch;        // 0x20
};
extern const AnimCodec kAnimCodecs[8];

Animation* Animation_Create(const AnimRef* ref, float time, float speed, int32_t mode); // 0x82241990
void AnimClipNode_InitPose(Pose* pose, const AnimAsset* asset);                         // 0x8223CB80
void AnimClipNode_InitClip(AnimClipNode* node, const AnimAsset* asset, const AnimEventAsset* events, float time,
                           float speed, int32_t mode); // 0x8223C828

void AnimClip_ctor(AnimClip* clip, const AnimAsset* asset);           // 0x82240540
void AnimClip_SetTarget(AnimClip* clip, Pose* pose);                  // 0x82233C20
uint8_t AnimClip_ResetRoots(const AnimClip* clip);                    // 0x82246CF8, the record's quaternion flag
void AnimPlayhead_Reset(AnimPlayhead* playhead);                      // 0x822404C0
void AnimClip_ComputeEndRootMotion(AnimClip* clip);                   // 0x821DB138
uint32_t AnimClip_RootValuesPerKey(const AnimClip* clip);             // 0x829FA2B0
void AnimClip_SetBlendsKeys(AnimClip* clip, int32_t blend);                         // 0x829FA1A0, sets blendsKeys
void AnimClip_GetRootStartPosition(const AnimClip* clip, float* x, float* y, float* z); // 0x829FA280
uint32_t AnimClip_DefaultAlloc(const AnimClip* clip);                 // 0x829FA1B8, the third block's bytes
void AnimClip_SetSwitchValues(AnimClip* clip, float* floats);                         // 0x829FA1B0
int32_t AnimClip_IsMirrored(const AnimClip* clip);                               // 0x829FA1A8
int32_t AnimClip_GetBlendsKeys(const AnimClip* clip);                             // 0x82A515F8, its blendsKeys
uint16_t AnimClip_GetSwitchCount(const AnimClip* clip);                       // 0x82204A80
void AnimClip_GetTargetPose(const AnimClip* clip, Pose** out);           // 0x82214920
int16_t AnimClip_GetLaps(const AnimClip* clip);                      // 0x821E3D58, the playhead's laps
uint16_t AnimPlayhead_GetAddedKeyCount(const AnimPlayhead* playhead);        // 0x8220FCF8
uint16_t AnimClip_GetRootMotionKeyCount(const AnimClip* clip);     // 0x8223CDC0, the root's key count
uint16_t AnimClip_GetKeyCount(const AnimClip* clip);              // 0x822218B8, the asset's key count
void AnimClip_FindKeys(const AnimClip* clip, float* t, uint32_t* keys, int32_t root); // 0x8220FD00
float Math_Ceil(float x);                                             // 0x8220FC90
float Math_Reciprocal(float x);                                       // 0x8220FF90
float AnimClip_LerpKey(float t, float a, float b);                    // 0x821ED5A8
float AnimClip_HoldKey(float t, float a);                    // 0x829FA528

uint32_t AnimClip_ScratchSize(const AnimClip* clip);                  // 0x82249728
uint32_t AnimClip_CodecScratchSize(const AnimBlock* block);           // 0x822496F8
void AnimClip_BlockInitScratch(void* scratch, const AnimBlock* block); // 0x82249788
void AnimClip_SetScratch(AnimClip* clip, void* scratch);              // 0x82249610

void AnimClip_GetSwitchValues(const AnimClip* clip, float** out);   // 0x82274AB8
void AnimClip_Evaluate(AnimClip* clip);                               // 0x82210828
void Pose_GetBonesInRange(Pose* pose, uint16_t* limit, const uint8_t** inRange); // 0x82209D50
uint16_t Pose_GetDepthBoneCount(const Pose* pose);                       // 0x82209D48
void Pose_GetChannelValues(const Pose* pose, float** out); // 0x82209DB8, the channels' floats
void Pose_UpdateBonesInRange(Pose* pose);                             // 0x82A02B70
void AnimClip_DecodeBlock(const AnimClip* clip, float t, const AnimBlock* block, float* out, uint8_t* presence,
                          const uint32_t* keys, const uint8_t* inRange, uint16_t count, uint16_t valuesPer,
                          void* scratch); // 0x82210758
void Pose_Mirror(Pose* pose);                                         // 0x82A028A8

// The codecs.
void AnimClip_DecodeUncompressed(const AnimClip* clip, float t, const void* header, float* out, uint8_t* presence,
                                 const uint32_t* keys, const uint8_t* inRange, uint16_t count, uint16_t valuesPer,
                                 void* scratch); // 0x829FA920
void AnimClip_DecodeQuatUncompressed(const AnimClip* clip, float t, const void* header, float* out,
                                     uint8_t* presence, const uint32_t* keys, const uint8_t* inRange, uint16_t count,
                                     uint16_t valuesPer, void* scratch); // 0x829FAD88
void AnimClip_DecodeQuatUncompressedHeld(const AnimUncompressedHeader* header, float* out,
                                                     const uint32_t* keys, uint16_t count,
                                                     uint16_t valuesPer); // 0x829FAAA0
void AnimClip_DecodeQuatUncompressedBlended(const AnimUncompressedHeader* header, float* out,
                                                     const uint32_t* keys, float t, uint16_t count,
                                                     uint16_t valuesPer); // 0x829FABB0
void AnimClip_DecodeBitstream(const AnimClip* clip, float t, const void* header, float* out, uint8_t* presence,
                              const uint32_t* keys, const uint8_t* inRange, uint16_t count, uint16_t valuesPer,
                              void* scratch); // 0x8220B118
void AnimClip_DecodeQuatBitstream(const AnimClip* clip, float t, const void* header, float* out, uint8_t* presence,
                                  const uint32_t* keys, const uint8_t* inRange, uint16_t count, uint16_t valuesPer,
                                  void* scratch); // 0x8220B1F8
uint32_t AnimClip_BitstreamScratchSize(const AnimBlock* block);              // 0x829FB028
void AnimClip_BitstreamInitScratch(void* scratch, const AnimBlock* block);     // 0x829FB040
void AnimClip_QuatBitstreamInitScratch(void* scratch, const AnimBlock* block); // 0x829FB060
void AnimClip_DecodeVariable(const AnimClip* clip, float t, const void* header, float* out, uint8_t* presence,
                             const uint32_t* keys, const uint8_t* inRange, uint16_t count, uint16_t valuesPer,
                             void* scratch); // 0x829FA758
void AnimClip_DecodeQuatVariable(const AnimClip* clip, float t, const void* header, float* out, uint8_t* presence,
                                 const uint32_t* keys, const uint8_t* inRange, uint16_t count, uint16_t valuesPer,
                                 void* scratch); // 0x829FA820
uint32_t AnimClip_VariableScratchSize(const AnimBlock* block);             // 0x829FA718
void AnimClip_VariableInitScratch(void* scratch, const AnimBlock* block); // 0x829FA730

// The bitstream's key cache, at the start of its scratch: two decoded keys and their bookkeeping.
struct AnimBitstreamCache
{
    float* slots;        // 0x00, the two slots
    uint32_t slotStride; // 0x04, a slot's stride in bytes
    uint8_t* slotOfKey;  // 0x08, per key the slot holding it, 0xFF for none
    int32_t slotKeys[2]; // 0x0C, each slot's key, -1 for none
    uint32_t slotAges[2]; // 0x14, each slot's age; 2 marks it in use
    uint32_t* animatedBits;  // 0x1C, a bit per animated value
    uint16_t unk20;
    uint16_t floatsPerItem;  // 0x22, the floats per item
    uint8_t* animatedWidths; // 0x24, the animated values' bit widths
    uint32_t slotBytes;      // 0x28, a slot's used bytes
    uint32_t itemsAreBones;  // 0x2C, 1 when the items are bones
};

// Turns the four keys' bits of a value into its floats: values, t, scale, base, out and the key after's.
using AnimBitstreamValue = void (*)(const uint32_t* values, float t, float scale, float base, float* out,
                                    float* next);
// Runs after a value is written and says where the following one goes.
using AnimBitstreamAfter = void (*)(float* out, const float* next, float t, uint8_t control, uint16_t* outIndex);

// The bitstream decoder's state, built on the stack for each block; 88 bytes on the Xbox. The direct path's key
// arrays only have room for two there, so its blend read past them; all four keys fit here.
struct AnimBitstreamDecoder
{
    const uint32_t* keyWords[4]; // 0x00, the words each key's bits are read from, null for a key the mode doesn't use
    uint32_t lastValues[4];      // 0x08, the last value read from each key
    uint8_t keyShifts[4];        // 0x10, the bits of the word already used
    const uint8_t* controlCursor; // 0x14, the control byte cursor
    const int16_t* base16Cursor;  // 0x18, the 16-bit base value cursor
    const int32_t* base32Cursor;  // 0x1C, the 32-bit base value cursor
    const uint8_t* widthCursor;   // 0x20, the bit width cursor
    AnimBitstreamValue defaultBlend;          // 0x24, the direct path's blend for values without their own
    const AnimBitstreamValue* valueBlends;    // 0x28, a blend per value
    const AnimBitstreamAfter* afterCallbacks; // 0x2C, a callback per value
    float blend;           // 0x30, the blend between the keys
    uint8_t unk34;
    uint8_t atHighNibble;         // 0x35, 1 when the next bit width is a byte's high nibble
    uint8_t unk36;
    uint8_t keyMask;               // 0x37, 2 holds the first key, 6 blends to the second
    uint16_t itemCount;            // 0x38, the items to decode
    uint16_t callbackItemCount;    // 0x3A
    uint32_t itemsAreBones;        // 0x3C
    const uint8_t* inRange;        // 0x40, per item: in range
    const float* outOfRangeFloats; // 0x44, the floats an item out of range takes
    const uint16_t* subset;        // 0x48, the items to decode
    uint32_t outOfRangeFloatCount; // 0x4C
    uint32_t floatsPerItem;        // 0x50
    AnimBitstreamCache* cache; // 0x54
};

void BitstreamDecode_Init(AnimBitstreamDecoder* decoder);                              // 0x82209F40
void AnimBitstream_SetItemCount(AnimBitstreamDecoder* decoder, uint16_t count);           // 0x82209FC0
void AnimBitstream_SetCallbackItemCount(AnimBitstreamDecoder* decoder, uint16_t count);           // 0x82209FC8
void AnimBitstream_SetFloatsPerItem(AnimBitstreamDecoder* decoder, uint32_t value);          // 0x82209D38
void AnimBitstream_SetCache(AnimBitstreamDecoder* decoder, AnimBitstreamCache* cache); // 0x82209FB0
void AnimBitstream_SetDefaultBlend(AnimBitstreamDecoder* decoder, AnimBitstreamValue blend); // 0x8222F080
void AnimBitstream_SetBlend(AnimBitstreamDecoder* decoder, float t);                                // 0x829FC5E8
void AnimBitstream_SetKeyMask(AnimBitstreamDecoder* decoder, uint8_t mode);             // 0x82209FB8
uint32_t AnimBitstream_StoredKeys(const AnimBitstreamHeader* header);                  // 0x821DCFB8, animated values
uint32_t AnimBitstream_ScratchSize(const AnimBitstreamHeader* header);                 // 0x821DD190
void AnimBitstream_InitScratch(AnimBitstreamCache* cache, const AnimBitstreamHeader* header, uint32_t quat); // 0x822354F8
void AnimBitstream_Prime(uint32_t items, AnimBitstreamCache* cache, const AnimBitstreamHeader* header); // 0x8220A178
// Fills one group's values into both slots: constants scaled, the rest 0 with their widths copied.
void AnimBitstream_PrimeGroup(const AnimBitstreamHeader* header, const uint8_t** data, const uint8_t** widths,
                              uint8_t** outWidths, AnimBitstreamCache* cache, uint8_t control, uint32_t* bitIndex,
                              uint32_t value, uint32_t outIndex, float* const* slots, bool* highNibble); // 0x82209FD0
void Bitstream_DecodeKeys(AnimBitstreamDecoder* decoder, const AnimBitstreamHeader* header, float* out,
                          const uint32_t* keys); // 0x8220AF98
void Bitstream_CacheKeys(const AnimBitstreamHeader* header, AnimBitstreamDecoder* decoder, const uint32_t* keys,
                         uint8_t mode); // 0x8220A6A8
void Bitstream_DecodeKeyFrame16(const AnimBitstreamHeader* header, AnimBitstreamDecoder* decoder,
                                const uint8_t* bits, float* out); // 0x829FBF00
void Bitstream_DecodeKeyFrame16Quat(const AnimBitstreamHeader* header, AnimBitstreamDecoder* decoder,
                                    const uint8_t* bits, float* out); // 0x82245B20
void Bitstream_DecodeKeyFrame32Quat(const AnimBitstreamHeader* header, AnimBitstreamDecoder* decoder,
                                    const uint8_t* bits, float* out); // 0x829FCE48
void Bitstream_Interpolate(AnimBitstreamDecoder* decoder, const uint32_t* keys, float* out); // 0x8220B0B8
void Bitstream_Hold(AnimBitstreamDecoder* decoder, const uint32_t* keys, float* out);        // 0x829FEB38
void Bitstream_Lerp(AnimBitstreamDecoder* decoder, const uint32_t* keys, float* out);        // 0x829FEBD8
void Bitstream_LerpBones(AnimBitstreamDecoder* decoder, const uint32_t* keys, float* out);   // 0x822216C8
void AnimClip_BitstreamInterpolateOther(AnimBitstreamDecoder* decoder, const uint32_t* keys, float* out); // 0x829FECC0
void AnimClip_BitstreamInterpolateOtherBones(AnimBitstreamDecoder* decoder, const uint32_t* keys,
                                             float* out); // 0x829FEE38
void AnimClip_BitstreamFindKeysDirect(AnimBitstreamDecoder* decoder, const AnimBitstreamHeader* header,
                                      const uint32_t* keys, uint8_t mode); // 0x829FC6B0
// Reads one value of every key in use, or only steps over it.
void AnimClip_BitstreamReadValue(AnimBitstreamDecoder* decoder, uint8_t width,
                                                    bool skip); // 0x829FC5F0
void AnimClip_BitstreamDecodeGroup(const AnimBitstreamHeader* header, AnimBitstreamDecoder* decoder,
                                           float* out, float* next, uint16_t* outIndex, uint16_t* value, bool after,
                                           bool skip); // 0x829FC778
void AnimClip_BitstreamDecodeDirect(const AnimBitstreamHeader* header, float* out,
                                    AnimBitstreamDecoder* decoder); // 0x829FCA30
void AnimClip_BitstreamDecodeDirectBones(const AnimBitstreamHeader* header, const uint32_t* keys, float* out,
                                         AnimBitstreamDecoder* decoder); // 0x829FD918
void AnimClip_GetCatmullRomWeights(float t, float* weights); // 0x829FD878
void AnimBitstream_GetBothKeyValues(const uint32_t* values, float t, float scale, float base, float* out, float* next); // 0x829FB080
void AnimBitstream_LerpValue(const uint32_t* values, float t, float scale, float base, float* out, float* next); // 0x829FB0C8
void AnimBitstream_FinishBlendedRotation(float* out, const float* next, float t, uint8_t control,
                                                     uint16_t* outIndex); // 0x829FA5D0
void Quaternion_NlerpShortest(const Vec4* a, const Vec4* b, float t, Vec4* out);            // 0x82221880
void Bitstream_Presence(const AnimBitstreamDecoder* decoder, const AnimBitstreamHeader* header, uint8_t* presence,
                        int32_t quat); // 0x8220B370

// Root motion.
void AnimClip_UpdateRootMotion(AnimClip* clip); // 0x82214930
void AnimClip_RootRotationDelta(Vec4* out, const Vec4* q, const Vec4* prev, const Vec4* end, int32_t laps,
                                uint8_t mirror, Vec4* accum); // 0x829FA350
float Quaternion_LengthSquared(const Vec4* q);                 // 0x822002A8
void Quaternion_Conjugate(const Vec4* q, Vec4* out);           // 0x822002D0
void Quaternion_Normalize(const Vec4* q, Vec4* out);           // 0x82200388
float Quaternion_WrapAngle(float angle);                       // 0x82208178
void Euler_ToQuaternion(uint32_t order, float a, float b, float c, Vec4* out); // 0x822081A8
void Quaternion_Rotate(const Vec4* q, const float* v, float* out);             // 0x8223CD10

// Events.
void AnimEventCursor_Init(AnimEventCursor* cursor, const AnimEventAsset* events); // 0x82C68398
void AnimEventCursor_SetPlayhead(AnimEventCursor* cursor, const AnimPlayhead* playhead); // 0x82C68748
bool AnimEventCursor_Collect(AnimEventCursor* cursor, AnimEventRecord* records, uint32_t* count); // 0x82C68558
bool AnimEvents_Scan(AnimEventRecord* records, uint32_t capacity, uint32_t* count, const AnimEvent* events,
                     uint32_t eventCount, float from, float to, bool backwards); // 0x82C683D8
float AnimPlayhead_GetPreviousTime(const AnimPlayhead* playhead);   // 0x82B6D878
int16_t AnimPlayhead_GetLaps(const AnimPlayhead* playhead); // 0x82B6D848
