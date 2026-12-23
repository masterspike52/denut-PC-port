#include "assets/record_types.h"

// Lists of XUI packages and scenes to open: UIRecord in game/scene_control_common.cpp, up to one of kind 0.
namespace assets
{
namespace
{
constexpr uint32_t kEnd = 0;
constexpr uint32_t kScene = 2;
constexpr uint32_t kPackage = 3;
constexpr uint32_t kNameBytes = 0x100;
} // namespace

void VisitXuiLoadList(Codec& c, uint32_t at)
{
    c.BeginList("records");
    while (c.Ok() && at < c.Size())
    {
        c.BeginItem();
        const uint32_t kind = c.U32("type", at);
        const uint32_t size = c.U32("size", at + 0x04);
        if (kind == kScene || kind == kPackage)
            c.Text("name", at + 0x08, kNameBytes);
        else if (kind != kEnd)
            c.Fail("a XUI load list record of an unknown kind");
        c.EndItem();
        if (size == 0)
            c.Fail("a XUI load list record without a size");
        at += size;
    }
    c.EndList();
}
} // namespace assets
