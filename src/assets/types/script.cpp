#include "assets/record_types.h"

// Script assets: ScriptCommandData in game/script_commands.h, its args by the command's type.
namespace assets
{
namespace
{
constexpr uint32_t kHeaderBytes = 8;
constexpr uint32_t kNameBytes = 0x40;
constexpr uint32_t kLongNameBytes = 0x100;
constexpr uint32_t kZonePairs = 6;

// Commands that are only their size and type.
bool IsBare(uint32_t type)
{
    return type == 0 || type == 26 || type == 27 || type == 94 || type == 95 || type == 113 || type == 119 ||
           type == 124 || type == 142 || type == 162 || type == 166;
}

bool HasOneAid(uint32_t type)
{
    return type == 2 || type == 17 || type == 82 || type == 134 || type == 147;
}

bool HasOneWord(uint32_t type)
{
    return type == 4 || type == 5 || type == 15 || type == 35 || type == 60 || type == 99 || type == 100 ||
           type == 101 || type == 102 || type == 118 || type == 120 || type == 138 || type == 140 || type == 148 ||
           type == 158 || type == 164;
}

bool HasNameAndWord(uint32_t type)
{
    return type == 34 || type == 72 || type == 93 || type == 103 || type == 109 || type == 137 || type == 139 ||
           type == 144 || type == 163;
}

void VisitCommand1(Codec& c, uint32_t at)
{
    c.Aid("unk08", at + 0x08);
    c.Aid("unk0C", at + 0x0C);
    c.Aid("unk10", at + 0x10);
    c.Aid("unk14", at + 0x14);
    c.Aid("unk18", at + 0x18);
    c.F32s("unk1C", at + 0x1C, 8);
}

void VisitCommand16(Codec& c, uint32_t at)
{
    c.Aid("unk08", at + 0x08);
    c.U8("unk0C", at + 0x0C);
    c.U8("unk0F", at + 0x0F);
    c.U32("unk10", at + 0x10);
    c.I32("unk14", at + 0x14);
    c.F32("unk18", at + 0x18);
}

void VisitCommand18(Codec& c, uint32_t at)
{
    c.Aid("unk08", at + 0x08);
    c.F32("unk0C", at + 0x0C);
    c.I32("unk10", at + 0x10);
    c.I32("unk14", at + 0x14);
    c.F32("unk18", at + 0x18);
    c.F32("unk1C", at + 0x1C);
}

void VisitCommand25(Codec& c, uint32_t at)
{
    c.U32("unk08", at + 0x08);
    c.F32("unk0C", at + 0x0C);
    c.U8("unk12", at + 0x12);
    c.U8("unk13", at + 0x13);
}

void VisitCommand39(Codec& c, uint32_t at)
{
    c.U32("unk08", at + 0x08);
    c.U32("unk0C", at + 0x0C);
    c.F32("unk10", at + 0x10);
    c.F32("unk14", at + 0x14);
    c.F32("unk1C", at + 0x1C);
    c.U32("unk20", at + 0x20);
}

void VisitCommand44(Codec& c, uint32_t at)
{
    c.Aid("unk08", at + 0x08);
    c.U32("unk0C", at + 0x0C);
    c.F32s("unk10", at + 0x10, 3);
    c.U32("unk1C", at + 0x1C);
}

void VisitCommand83(Codec& c, uint32_t at)
{
    c.U32("unk08", at + 0x08);
    c.F32("unk0C", at + 0x0C);
    c.F32("unk10", at + 0x10);
    c.F32("unk14", at + 0x14);
    c.F32("unk18", at + 0x18);
    c.F32("unk1C", at + 0x1C);
    c.F32("unk20", at + 0x20);
    c.U32("unk24", at + 0x24);
    c.F32("unk28", at + 0x28);
    c.F32("unk2C", at + 0x2C);
    c.F32s("unk30", at + 0x30, 4);
    c.U32("unk40", at + 0x40);
    c.U32("unk44", at + 0x44);
    c.F32("unk48", at + 0x48);
}

void VisitCommand105(Codec& c, uint32_t at)
{
    c.I32("unk08", at + 0x08);
    c.U8s("unk0C", at + 0x0C, 4);
    c.Aid("unk10", at + 0x10);
    c.Aid("unk14", at + 0x14);
    c.U32("unk18", at + 0x18);
    c.Aid("unk1C", at + 0x1C);
    c.F32s("unk20", at + 0x20, 18);
    c.U32("unk68", at + 0x68);
    c.U32("unk6C", at + 0x6C);
    c.Aid("unk70", at + 0x70);
    c.F32s("unk74", at + 0x74, 11);
}

void VisitCommand111(Codec& c, uint32_t at)
{
    c.Text("unk08", at + 0x08, kNameBytes);
    c.Text("unk48", at + 0x48, kNameBytes);
    c.Aid("unk88", at + 0x88);
    c.Aid("unk8C", at + 0x8C);
    c.Aid("unk90", at + 0x90);
    c.Aid("unk94", at + 0x94);
}

void VisitCommand114(Codec& c, uint32_t at)
{
    c.Aid("unk08", at + 0x08);
    c.I32("unk0C", at + 0x0C);
    c.F32("unk10", at + 0x10);
    c.F32("unk14", at + 0x14);
    c.F32("unk18", at + 0x18);
    c.F32("unk1C", at + 0x1C);
    c.I32("unk20", at + 0x20);
}

void VisitCommand115(Codec& c, uint32_t at)
{
    c.Aid("unk08", at + 0x08);
    c.I32("unk0C", at + 0x0C);
    c.F32("unk10", at + 0x10);
    c.F32("unk14", at + 0x14);
    c.F32("unk18", at + 0x18);
}

void VisitCommand122(Codec& c, uint32_t at)
{
    c.Aid("unk08", at + 0x08);
    c.Aid("unk0C", at + 0x0C);
    c.U32("unk10", at + 0x10);
    c.F32("unk14", at + 0x14);
    c.F32("unk18", at + 0x18);
}

// Copied as it is over LevelWaterBody54's swellScale to waterKind, in game/entity_math.h.
void VisitCommand125(Codec& c, uint32_t at)
{
    c.F32s("unk08", at + 0x08, 13);
    c.U8s("unk3C", at + 0x3C, 4);
    c.F32("unk40", at + 0x40);
    c.U8s("unk44", at + 0x44, 4);
    c.F32s("unk48", at + 0x48, 12);
    c.U8s("unk78", at + 0x78, 4);
    c.F32("unk7C", at + 0x7C);
    c.F32("unk80", at + 0x80);
    c.F32("unk84", at + 0x84);
    c.F32s("unk88", at + 0x88, 7);
    c.U8s("unkA4", at + 0xA4, 4);
    c.U8s("unkA8", at + 0xA8, 4);
    c.F32("unkAC", at + 0xAC);
    c.F32("unkB0", at + 0xB0);
    c.F32("unkB4", at + 0xB4);
    c.Aid("pixelShaderAsset", at + 0xB8);
    c.Aid("vertexShaderAsset", at + 0xBC);
    c.I32("extraTextureAssetCount", at + 0xC0);
    c.Aids("extraTextureAssets", at + 0xC4, 4);
    c.I32("turnCount", at + 0xD4);
    c.F32s("turns", at + 0xD8, 9);
    c.Aids("textureAssets", at + 0xFC, 8);
    c.I32("unk11C", at + 0x11C);
    c.U32("waterKind", at + 0x120);
}

void VisitCommand126(Codec& c, uint32_t at)
{
    c.I32("unk08", at + 0x08);
    c.U32("unk0C", at + 0x0C);
    c.F32("unk10", at + 0x10);
    c.F32("unk14", at + 0x14);
    c.F32("unk1C", at + 0x1C);
}

void VisitCommand127(Codec& c, uint32_t at)
{
    c.Aid("unk08", at + 0x08);
    c.F32("unk0C", at + 0x0C);
    c.U32("unk10", at + 0x10);
    c.U32("unk14", at + 0x14);
}

void VisitZonePair(Codec& c, uint32_t at)
{
    c.U32("unk00", at);
    c.U32("unk04", at + 0x04);
}

void VisitCommand133(Codec& c, uint32_t at)
{
    c.U32("unk08", at + 0x08);
    c.List("unk0C", at + 0x0C, kZonePairs, 8, VisitZonePair);
}

void VisitCommand135(Codec& c, uint32_t at)
{
    c.U32("unk08", at + 0x08);
    c.F32("unk0C", at + 0x0C);
    c.F32("unk10", at + 0x10);
    c.F32("unk14", at + 0x14);
    c.F32("unk18", at + 0x18);
    c.F32("unk1C", at + 0x1C);
    c.F32("unk20", at + 0x20);
    c.F32("unk24", at + 0x24);
}

void VisitCommand150(Codec& c, uint32_t at)
{
    c.U32("unk08", at + 0x08);
    c.U32("unk0C", at + 0x0C);
    c.U32("unk10", at + 0x10);
    c.U32("unk14", at + 0x14);
    c.F32("unk18", at + 0x18);
    c.F32("unk1C", at + 0x1C);
    c.U32("unk20", at + 0x20);
}

// Five colours, a byte a channel.
void VisitCommand160(Codec& c, uint32_t at)
{
    c.U8s("unk08", at + 0x08, 4);
    c.U8s("unk0C", at + 0x0C, 4);
    c.U8s("unk10", at + 0x10, 4);
    c.U8s("unk14", at + 0x14, 4);
    c.U8s("unk18", at + 0x18, 4);
}

void VisitCommand167(Codec& c, uint32_t at)
{
    c.Aids("unk08", at + 0x08, 6);
    c.F32("unk20", at + 0x20);
    c.I32("unk24", at + 0x24);
    c.I32("unk28", at + 0x28);
    c.F32("unk2C", at + 0x2C);
    c.F32("unk30", at + 0x30);
}

// The commands whose args start with a char array.
bool VisitNamed(Codec& c, uint32_t at, uint32_t type)
{
    if (HasNameAndWord(type))
    {
        c.Text("unk08", at + 0x08, kNameBytes);
        c.U32("unk48", at + 0x48);
    }
    else if (type == 50 || type == 156)
        c.Text("unk08", at + 0x08, kNameBytes);
    else if (type == 80)
        c.Text("unk08", at + 0x08, kLongNameBytes);
    else if (type == 87)
    {
        c.Text("unk08", at + 0x08, kNameBytes);
        c.Aid("unk48", at + 0x48);
        c.U32("unk4C", at + 0x4C);
    }
    else if (type == 88)
    {
        c.Text("unk08", at + 0x08, kNameBytes);
        c.U32("unk4C", at + 0x4C);
        c.U32("unk50", at + 0x50);
    }
    else if (type == 96)
    {
        c.Text("unk08", at + 0x08, kNameBytes);
        c.Aid("unk48", at + 0x48);
        c.I32("unk4C", at + 0x4C);
    }
    else if (type == 111)
        VisitCommand111(c, at);
    else if (type == 136)
    {
        c.Text("unk08", at + 0x08, kLongNameBytes);
        c.U32("unk108", at + 0x108);
    }
    else if (type == 152)
    {
        c.Text("unk08", at + 0x08, kNameBytes);
        c.F32("unk48", at + 0x48);
        c.F32("unk4C", at + 0x4C);
    }
    else if (type == 159)
    {
        c.Text("unk08", at + 0x08, kLongNameBytes);
        c.U32("unk108", at + 0x108);
        c.U32("unk10C", at + 0x10C);
    }
    else if (type == 161)
    {
        c.Text("unk08", at + 0x08, 0x20);
        c.F32("unk28", at + 0x28);
    }
    else
        return false;
    return true;
}

// The commands of a few words.
bool VisitShort(Codec& c, uint32_t at, uint32_t type)
{
    if (HasOneAid(type))
        c.Aid("unk08", at + 0x08);
    else if (HasOneWord(type))
        c.U32("unk08", at + 0x08);
    else if (type == 129 || type == 130 || type == 151)
        c.I32("unk08", at + 0x08);
    else if (type == 89 || type == 149)
        c.F32("unk08", at + 0x08);
    else if (type == 3)
    {
        c.Aid("unk0C", at + 0x0C);
        c.Aid("unk10", at + 0x10);
    }
    else if (type == 28)
    {
        c.I32("unk08", at + 0x08);
        c.U32("unk0C", at + 0x0C);
    }
    else if (type == 45)
    {
        c.U32("unk08", at + 0x08);
        c.F32("unk0C", at + 0x0C);
    }
    else if (type == 52)
        c.U32("unk0C", at + 0x0C);
    else if (type == 78)
    {
        c.Aid("unk08", at + 0x08);
        c.Aid("unk0C", at + 0x0C);
    }
    else if (type == 84)
        c.F32s("unk08", at + 0x08, 7);
    else if (type == 90 || type == 123)
    {
        c.Aid("unk08", at + 0x08);
        c.I32("unk0C", at + 0x0C);
    }
    else if (type == 108)
        c.F32s("unk08", at + 0x08, 5);
    else if (type == 117)
    {
        c.U32("unk08", at + 0x08);
        c.Text("unk0C", at + 0x0C, kNameBytes);
    }
    else if (type == 121)
    {
        c.Aid("unk08", at + 0x08);
        c.F32s("unk0C", at + 0x0C, 9);
    }
    else if (type == 128)
        c.Aids("unk08", at + 0x08, 6);
    else if (type == 132 || type == 141)
    {
        c.U32("unk08", at + 0x08);
        c.U32("unk0C", at + 0x0C);
    }
    else if (type == 146)
    {
        c.Aid("unk08", at + 0x08);
        c.U32("unk0C", at + 0x0C);
    }
    else if (type == 153)
    {
        c.I32("simSizeShift", at + 0x08);
        c.I32("diffusionPasses", at + 0x0C);
        c.F32s("unk10", at + 0x10, 11);
    }
    else if (type == 154)
        c.Aids("unk08", at + 0x08, 10);
    else
        return false;
    return true;
}

bool VisitLong(Codec& c, uint32_t at, uint32_t type)
{
    if (type == 1)
        VisitCommand1(c, at);
    else if (type == 16)
        VisitCommand16(c, at);
    else if (type == 18)
        VisitCommand18(c, at);
    else if (type == 25)
        VisitCommand25(c, at);
    else if (type == 39)
        VisitCommand39(c, at);
    else if (type == 44)
        VisitCommand44(c, at);
    else if (type == 83)
        VisitCommand83(c, at);
    else if (type == 105)
        VisitCommand105(c, at);
    else if (type == 114)
        VisitCommand114(c, at);
    else if (type == 115)
        VisitCommand115(c, at);
    else if (type == 122)
        VisitCommand122(c, at);
    else if (type == 125)
        VisitCommand125(c, at);
    else if (type == 126)
        VisitCommand126(c, at);
    else if (type == 127)
        VisitCommand127(c, at);
    else if (type == 133)
        VisitCommand133(c, at);
    else if (type == 135)
        VisitCommand135(c, at);
    else if (type == 150)
        VisitCommand150(c, at);
    else if (type == 160)
        VisitCommand160(c, at);
    else if (type == 167)
        VisitCommand167(c, at);
    else
        return false;
    return true;
}
} // namespace

void VisitScript(Codec& c, uint32_t at)
{
    c.BeginList("records");
    while (c.Ok() && at < c.Size())
    {
        c.BeginItem();
        const uint32_t size = c.U32("size", at);
        const uint32_t type = static_cast<uint32_t>(c.I32("type", at + 0x04));
        if (!IsBare(type) && !VisitShort(c, at, type) && !VisitNamed(c, at, type) && !VisitLong(c, at, type))
            c.Fail("a script command of an unknown type");
        c.EndItem();
        if (size < kHeaderBytes)
            c.Fail("a script command without a size");
        at += size;
    }
    c.EndList();
}
} // namespace assets
