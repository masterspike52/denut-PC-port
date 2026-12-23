#include "assets/record_types.h"

// Particle scripts: the records Particle_RunScript (game/particles.cpp) runs, each a ParticleScriptRecord and more.
namespace assets
{
namespace
{
constexpr int32_t kEnd = 2;

// ParticleScriptRangesRecord.
void VisitRanges(Codec& c, uint32_t at)
{
    c.F32s("valuesMin", at + 0x08, 3);
    c.F32s("valuesMax", at + 0x14, 3);
    c.U32("startsAtRandom", at + 0x20);
    c.F32s("start", at + 0x24, 3);
    c.F32s("speeds", at + 0x30, 3);
}

// ParticleScriptFadeRecord.
void VisitFade(Codec& c, uint32_t at)
{
    c.U8s("target", at + 0x08, 4);
    c.F32("timeMin", at + 0x0C);
    c.F32("timeMax", at + 0x10);
}

// Each type's bytes, as its case steps over them; 0 for a type no particle script uses.
uint32_t RecordBytes(int32_t type)
{
    if (type == kEnd)
        return 0x08;
    if (type == 7003 || type == 7006 || type == 7015 || type == 7021 || type == 7026)
        return 0x0C;
    if (type == 7001 || type == 7018 || type == 7022)
        return 0x10;
    if (type == 7009 || type == 7010 || type == 7017)
        return 0x14;
    if (type == 7023)
        return 0x20;
    if (type == 7020 || type == 7027)
        return 0x3C;
    return 0;
}
} // namespace

void VisitFxParticle(Codec& c, uint32_t at)
{
    c.BeginList("records");
    while (c.Ok() && at < c.Size())
    {
        c.BeginItem();
        const uint32_t size = c.U32("size", at);
        const int32_t type = c.I32("type", at + 0x04);
        if (type == 7001)
            c.U8s("channels", at + 0x08, 8); // the script's first five; nothing reads the rest
        else if (type == 7003 || type == 7015 || type == 7026)
            c.F32s("values", at + 0x08, 1);
        else if (type == 7006 || type == 7021)
            c.U32s("values", at + 0x08, 1);
        else if (type == 7009 || type == 7010)
            VisitFade(c, at);
        else if (type == 7017)
            c.F32s("values", at + 0x08, 3);
        else if (type == 7018)
            c.U32s("values", at + 0x08, 2);
        else if (type == 7020 || type == 7027)
            VisitRanges(c, at);
        else if (type == 7022)
            c.F32s("values", at + 0x08, 2);
        else if (type == 7023)
        {
            c.F32s("valuesMin", at + 0x08, 3);
            c.F32s("valuesMax", at + 0x14, 3);
        }
        c.EndItem();
        if (size == 0 || size != RecordBytes(type))
            c.Fail("a particle record of an unknown type or size");
        at += size;
    }
    c.EndList();
}
} // namespace assets
