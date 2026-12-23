#include "assets/record_types.h"
#include "assets/types/objparams.h"

// Object parameters: ObjCreateParams in game/objects.h, then what its class adds, found by its name as the game does.
namespace assets
{
namespace
{
void VisitCreateParams(Codec& c, uint32_t at)
{
    c.U16("size", at);
    c.Text("tagName", at + 0x02, 0x40);
    c.U32("worldAddress", at + 0x84);
    c.Aid("assetId", at + 0x88);
    c.U32("notNetworked", at + 0x8C);
    c.U32("isRemote", at + 0x90);
    c.U32("typeBits", at + 0x94);
}

bool VisitClass(Codec& c, uint32_t at, std::string_view name, std::span<const ObjParamsClass> classes)
{
    for (const ObjParamsClass& row : classes)
    {
        if (name == row.name)
        {
            if (c.Size() < row.size)
                c.Fail("object parameters shorter than their class's");
            row.visit(c, at);
            return true;
        }
    }
    return false;
}
} // namespace

void VisitParamsSound(Codec& c, uint32_t at)
{
    c.Text("name", at, 0x10);
    c.Text("groupName", at + 0x10, 0x10);
    c.U32("kindFlags", at + 0x20);
    c.F32("secondCueCount", at + 0x24);
    c.F32("maxMultiplier", at + 0x28);
    c.I32("maxSlots", at + 0x2C);
    c.F32("priority", at + 0x30);
    c.F32("minPlayTime", at + 0x34);
    c.Aid("cue", at + 0x38);
    c.Aid("secondCue", at + 0x3C);
}

void VisitParamsEditor(Codec& c, uint32_t at)
{
    c.Aid("cursorModel", at);
    c.Aid("cueTable", at + 0x04);
    c.Aid("markerTexture", at + 0x08);
    c.Aid("startEffect", at + 0x0C);
    c.F32("reach", at + 0x10);
    c.F32("turnRepeatDelay", at + 0x14);
    c.Aid("vertexShader", at + 0x18);
    c.Aid("firstPixelShader", at + 0x1C);
    c.Aid("secondPixelShader", at + 0x20);
    c.F32("minDamageDelay", at + 0x24);
    c.F32("maxDamageDelay", at + 0x28);
    c.F32("damage", at + 0x2C);
}

void VisitParamsName(Codec& c, uint32_t at)
{
    c.Text("name", at, 0x40);
}

void VisitObjParams(Codec& c, uint32_t at)
{
    const std::string name = c.Text("definitionName", at + 0x42, 0x40);
    VisitCreateParams(c, at);
    if (!VisitClass(c, at, name, ActorParamsClasses()) && !VisitClass(c, at, name, AvatarParamsClasses()) &&
        !VisitClass(c, at, name, BlockParamsClasses()) && !VisitClass(c, at, name, PropsParamsClasses()) &&
        !VisitClass(c, at, name, SceneParamsClasses()) && !VisitClass(c, at, name, StateParamsClasses()) &&
        !VisitClass(c, at, name, StrategyParamsClasses()))
        c.Fail("object parameters of an unknown class");
}
} // namespace assets
