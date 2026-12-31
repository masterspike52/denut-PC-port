#pragma once

#include <cstdint>

#include "assets/codec.h"

// An animation: AnimAsset in game/anim_clip.h, with its AnimBlocks, their BITSTREAM headers, its AnimRootRecord,
// and the Skeleton (game/model_instance.h) and RenderGraphProperties (game/render_graph.h) it names its channels by.
namespace assets
{
constexpr uint32_t kAnimBytes = 0x60;
constexpr uint32_t kAnimBlockBytes = 0x1C;
constexpr uint32_t kAnimBitstreamBytes = 0x28;
constexpr uint32_t kAnimRootBytes = 0x2C;
constexpr uint32_t kAnimPropertiesBytes = 0x10;
constexpr uint32_t kAnimPropertyBytes = 0x0C;
constexpr uint32_t kAnimSkeletonBytes = 0x30;
constexpr uint32_t kAnimBoneBytes = 0x34;
constexpr uint32_t kAnimGroupValues = 9;       // the values a group of control bytes covers
constexpr uint32_t kAnimGroupBytes = 3;        // the control bytes of a group at most
// The bit reader loads the word after the one it's in, and in six anims it reads up to 65 bits past a key's bytes.
constexpr uint32_t kAnimReadAheadBytes = 16;
constexpr uint32_t kAnimWideBaseBytes = 4;
constexpr uint32_t kAnimNarrowBaseBytes = 2;

// RenderGraphProperty.
inline void VisitAnimProperty(Codec& c, uint32_t at)
{
    c.PointerText("name", at);
    c.PointerText("alternateName", at + 0x04);
    c.U32("propertyValue", at + 0x08);
}

// RenderGraphProperties. An index would point into the array itself, but no anim has one.
inline void VisitAnimProperties(Codec& c, uint32_t at)
{
    const uint32_t count = c.U32("propertyCount", at);
    c.PointerList("properties", at + 0x04, count, kAnimPropertyBytes, VisitAnimProperty);
    if (c.BeginPointer("alternateNameIndex", at + 0x08, 0) != 0 || c.BeginPointer("nameIndex", at + 0x0C, 0) != 0)
        c.Fail("an anim's properties have an index");
}

// SkeletonBone.
inline void VisitAnimBone(Codec& c, uint32_t at)
{
    c.F32s("parentOffset", at, 3);
    c.F32s("position", at + 0x0C, 3);
    c.F32s("rotation", at + 0x18, 4);
    c.U16("parent", at + 0x28);
    c.U16("firstChild", at + 0x2A);
    c.U16("nextSibling", at + 0x2C);
    c.U16("unk2E", at + 0x2E);
    c.U16("mirrorBone", at + 0x30);
    c.U8("depth", at + 0x32);
    c.U8("unk33", at + 0x33);
}

// Skeleton.
inline void VisitAnimSkeleton(Codec& c, uint32_t at)
{
    c.Text("typeName", at, 0x0A);
    c.Text("version", at + 0x0A, 0x10);
    const uint32_t bones = c.U16("boneCount", at + 0x1A);
    c.U16("floatChannelCount", at + 0x1C);
    c.U16("extraChannelCount", at + 0x1E);
    c.PointerRecord("boneProperties", at + 0x20, kAnimPropertiesBytes, VisitAnimProperties);
    c.PointerRecord("floatChannelProperties", at + 0x24, kAnimPropertiesBytes, VisitAnimProperties);
    c.PointerRecord("extraChannelProperties", at + 0x28, kAnimPropertiesBytes, VisitAnimProperties);
    c.PointerList("bones", at + 0x2C, bones, kAnimBoneBytes, VisitAnimBone);
}

// The control bytes, as AnimClip's BITSTREAM decoders step through them: the low 2 bits of a group's first byte
// say how many of its three runs of values are present, and each run past the first adds a byte.
inline void VisitAnimControls(Codec& c, uint32_t slot, uint32_t groups)
{
    const uint32_t controls = c.BeginPointer("controlBytes", slot, groups * kAnimGroupBytes);
    if (controls == 0)
        return;
    uint32_t at = controls;
    c.BeginList("controlBytes");
    for (uint32_t i = 0; i < groups && c.Ok(); ++i)
    {
        c.BeginItem();
        const uint32_t kind = c.U8("control0", at) & 3;
        at += 1;
        if (kind != 0)
        {
            c.U8("control1", at);
            at += 1;
        }
        if (kind == 3)
        {
            c.U8("control2", at);
            at += 1;
        }
        c.EndItem();
    }
    c.EndList();
}

// AnimBitstreamHeader. The keys' bits are read as whole 32-bit words, low bits first, so that's what they're kept as.
inline void VisitAnimBitstream(Codec& c, uint32_t at)
{
    c.F32("unk00", at);
    const uint32_t baseBytes = c.U16("baseBytes", at + 0x18);
    const uint32_t widthBytes = c.U16("keyBitsOffset", at + 0x1A);
    const uint32_t keyBytes = c.U16("bytesPerKey", at + 0x1C);
    const uint32_t values = c.U16("valuesPerItem", at + 0x1E);
    c.U16("cachedFloatsPerItem", at + 0x20);
    const uint32_t items = c.U16("itemCount", at + 0x22);
    const uint32_t keys = c.U16("keyCount", at + 0x24);
    const uint32_t wide = c.U8("isWide", at + 0x26);
    c.PointerF32s("scales", at + 0x04, values);
    c.PointerF32s("defaults", at + 0x08, values);
    VisitAnimControls(c, at + 0x0C, items * ((values + kAnimGroupValues - 1) / kAnimGroupValues));
    c.PointerU8s("widths", at + 0x14, widthBytes); // on the disc these are the bytes "bases" leaves out

    const uint32_t bitsAt = baseBytes + widthBytes;
    const uint32_t bitWords = (keyBytes * keys + 3) / 4;
    if (bitsAt % 4 != 0)
        c.Fail("an anim's keys don't start at a word");
    const uint32_t data = c.BeginPointer("bases", at + 0x10, bitsAt + bitWords * 4 + kAnimReadAheadBytes);
    if (data == 0)
        return;
    c.BeginRecord("bases");
    if (wide != 0)
        c.I32s("bases", data, baseBytes / kAnimWideBaseBytes);
    else
        c.I16s("bases", data, baseBytes / kAnimNarrowBaseBytes);
    c.U32s("keys", data + bitsAt, bitWords);
    c.EndRecord();
}

// AnimBlock. Animation_Init writes its codec; the name's bytes past its zero are the exporter's fill.
inline void VisitAnimBlock(Codec& c, uint32_t at)
{
    const std::string codec = c.Text("codecName", at, 0x16);
    if (codec == "BITSTREAM" || codec == "BITSTREAM32" || codec == "QUAT_BITSTREAM" || codec == "QUAT_BITSTREAM32")
        c.PointerRecord("header", at + 0x18, kAnimBitstreamBytes, VisitAnimBitstream);
    else if (c.BeginPointer("header", at + 0x18, 0) != 0)
        c.Fail("an anim codec without a visitor");
}

// AnimRootRecord. A key holds the values its bytes turn on, a quaternion counting as four; the keys are the
// animation's at the root's own rate, rounded up so the last one stays (AnimClip_ComputeEndRootMotion).
inline void VisitAnimRoot(Codec& c, uint32_t at, uint32_t animKeys)
{
    const float rate = c.F32("keyRate", at + 0x28);
    uint32_t keys = 0;
    if (animKeys != 0 && rate > 0.0f && rate <= 1.0f)
    {
        const float last = static_cast<float>(animKeys - 1) * rate;
        keys = static_cast<uint32_t>(last) + 1;
        if (static_cast<float>(static_cast<uint32_t>(last)) < last)
            keys += 1;
    }
    else
    {
        c.Fail("an anim's root has no keys");
    }
    c.F32s("startPosition", at, 3);
    c.F32s("angles", at + 0x0C, 4); // three angles, which no code reads
    uint32_t values = 0;
    uint32_t angles = 0;
    if (c.U8("translationAnimated0", at + 0x1C) != 0)
        values += 1;
    if (c.U8("translationAnimated1", at + 0x1D) != 0)
        values += 1;
    if (c.U8("translationAnimated2", at + 0x1E) != 0)
        values += 1;
    if (c.U8("rotationAnimated0", at + 0x1F) != 0)
        angles += 1;
    if (c.U8("rotationAnimated1", at + 0x20) != 0)
        angles += 1;
    if (c.U8("rotationAnimated2", at + 0x21) != 0)
        angles += 1;
    c.U8("rotationFlag", at + 0x22);
    if (c.U8("usesQuaternion", at + 0x23) != 0 && angles != 0)
        angles = 4;
    c.PointerF32s("keys", at + 0x24, keys * (values + angles));
}

// The depth remap, whose last entry is the bone count.
inline void VisitAnimDepths(Codec& c, uint32_t slot, uint32_t bones)
{
    const uint32_t depths = c.BeginPointer("depthRemap", slot, (bones + 1) * 2);
    if (depths == 0)
        return;
    uint32_t count = 0;
    bool more = true;
    c.BeginList("depthRemap");
    while (more && c.Ok())
    {
        if (count > bones)
            c.Fail("an anim's depth remap doesn't end");
        c.BeginItem();
        more = c.U16("depthEnd", depths + count * 2) != bones;
        c.EndItem();
        count += 1;
    }
    c.EndList();
}

// AnimAsset, kAnimBytes.
inline void VisitAnimRecord(Codec& c, uint32_t at)
{
    c.Text("typeName", at, 0x0A);
    c.Text("version", at + 0x0A, 0x12);
    c.F32("length", at + 0x1C);
    const uint32_t bones = c.U16("boneCount", at + 0x20);
    const uint32_t keys = c.U16("keyCount", at + 0x22);
    c.U16("valuesPerBone", at + 0x50);
    c.U16("floatChannelCount", at + 0x52);
    c.U16("switchCount", at + 0x54);
    c.U16("extraChannelCount", at + 0x56);
    c.F32("keyRate", at + 0x5C);
    c.PointerRecord("boneBlock", at + 0x24, kAnimBlockBytes, VisitAnimBlock);
    c.PointerRecord("channelBlock", at + 0x28, kAnimBlockBytes, VisitAnimBlock);
    c.PointerRecord("switchBlock", at + 0x2C, kAnimBlockBytes, VisitAnimBlock);
    const uint32_t root = c.BeginPointer("rootRecord", at + 0x30, kAnimRootBytes);
    if (root != 0)
    {
        c.BeginRecord("rootRecord");
        VisitAnimRoot(c, root, keys);
        c.EndRecord();
    }
    c.PointerU8s("undoParentScaleBits", at + 0x34, (bones + 31) / 32 * 4);
    c.PointerRecord("groupProperties0", at + 0x38, kAnimPropertiesBytes, VisitAnimProperties);
    c.PointerRecord("groupProperties1", at + 0x3C, kAnimPropertiesBytes, VisitAnimProperties);
    c.PointerRecord("groupProperties2", at + 0x40, kAnimPropertiesBytes, VisitAnimProperties);
    c.PointerRecord("groupProperties3", at + 0x44, kAnimPropertiesBytes, VisitAnimProperties);
    c.PointerRecord("skeleton", at + 0x48, kAnimSkeletonBytes, VisitAnimSkeleton);
    VisitAnimDepths(c, at + 0x4C, bones);
}
} // namespace assets
