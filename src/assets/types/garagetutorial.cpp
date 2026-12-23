#include "assets/record_types.h"

// Garage tutorial assets: the steps garage_tutorial.cpp runs, each a kind, its size in bytes and its values.
namespace assets
{
namespace
{
constexpr uint32_t kPickStep = 0;
constexpr uint32_t kModeStep = 1;
constexpr uint32_t kPageStep = 2;
constexpr uint32_t kDialogStep = 3;
constexpr uint32_t kPlaceStep = 4;
constexpr uint32_t kFlagStep = 5;
constexpr uint32_t kMovieStep = 7;
constexpr uint32_t kEndStep = 8;
constexpr uint32_t kBareBytes = 8; // kinds 6 and 8 are only their two words

void VisitPickStep(Codec& c, uint32_t at)
{
    c.Aid("unk08", at + 0x08);
    c.I32("unk0C", at + 0x0C);
    c.I32("unk10", at + 0x10);
    c.I32("unk14", at + 0x14);
}

void VisitDialogStep(Codec& c, uint32_t at)
{
    c.Aid("unk08", at + 0x08);
    c.F32("unk0C", at + 0x0C);
    c.I32("unk10", at + 0x10);
}

void VisitPlaceStep(Codec& c, uint32_t at)
{
    c.I32("unk08", at + 0x08);
    c.I32("unk0C", at + 0x0C);
    c.I32("unk10", at + 0x10);
    c.I32("unk14", at + 0x14);
    c.I32("unk18", at + 0x18);
    c.I32("unk1C", at + 0x1C);
    c.I32("unk20", at + 0x20);
    c.Aid("unk24", at + 0x24);
}

void VisitMovieStep(Codec& c, uint32_t at)
{
    c.Aid("unk08", at + 0x08);
    c.Aid("unk0C", at + 0x0C);
}
} // namespace

void VisitGarageTutorial(Codec& c, uint32_t at)
{
    c.BeginList("steps");
    while (c.Ok() && at < c.Size())
    {
        c.BeginItem();
        const uint32_t kind = c.U32("unk00", at);
        const uint32_t size = c.U32("unk04", at + 0x04);
        if (kind == kPickStep)
            VisitPickStep(c, at);
        else if (kind == kModeStep || kind == kPageStep || kind == kFlagStep)
            c.I32("unk08", at + 0x08);
        else if (kind == kDialogStep)
            VisitDialogStep(c, at);
        else if (kind == kPlaceStep)
            VisitPlaceStep(c, at);
        else if (kind == kMovieStep)
            VisitMovieStep(c, at);
        else if (kind > kEndStep || size != kBareBytes)
            c.Fail("a garage tutorial step of an unknown kind");
        c.EndItem();
        if (size == 0)
            c.Fail("a garage tutorial step without a size");
        at += size;
    }
    c.EndList();
}
} // namespace assets
