#include "assets/record_types.h"

// Marker assets: LevelElement and the types derived from it in game/level_elements.h and level_elements.cpp, one
// after another to the asset's end.
namespace assets
{
namespace
{
constexpr uint32_t kHeaderBytes = 0x34;
constexpr uint32_t kNameBytes = 0x40;

void VisitHeader(Codec& c, uint32_t at)
{
    c.U16("id", at + 0x06);
    c.U16("linkedElementId", at + 0x08);
    c.U16("groupElementId", at + 0x0A);
    c.U32("gameRef", at + 0x0C);
    c.U8("staysAfterGame", at + 0x10);
    c.U8("isNetworked", at + 0x11);
    c.U8("needsLonePlayer", at + 0x12);
    c.U8("sitsOnBase", at + 0x13);
    c.F32s("position", at + 0x14, 3);
    c.F32s("anglesAndScale", at + 0x20, 4);
    c.U32("typeBits", at + 0x30);
}

// Element type 2. Its memberIds is only filled in while the game runs.
void VisitGroupElement(Codec& c, uint32_t at)
{
    c.I32("anyMemberApplies", at + 0x38);
    c.I32("unk3C", at + 0x3C);
}

// Element type 4.
void VisitPlayerSpawnElement(Codec& c, uint32_t at)
{
    c.I32("spawnId", at + 0x34);
    c.Text("droneActionName", at + 0x38, kNameBytes);
    c.I32("waitsForCommand", at + 0x78);
}

// Element type 5.
void VisitAvatarElement(Codec& c, uint32_t at)
{
    c.Aid("modelId", at + 0x34);
    c.Aid("animationId", at + 0x38);
    c.Aid("animationEventsId", at + 0x3C);
    c.I32("unk44", at + 0x44);
    c.I32("placesByBase", at + 0x48);
    c.Text("indicatorName", at + 0x4C, kNameBytes);
}

// ActorSpawnEffects, which the element's actor gets.
void VisitActorEffects(Codec& c, uint32_t at)
{
    c.Aids("particles", at + 0x00, 3);
    c.U32("soundCue", at + 0x0C);
    c.I32("gridKind", at + 0x10);
    c.F32("gridSpread", at + 0x14);
    c.F32("gridWindow", at + 0x18);
}

// Element type 6.
void VisitActorElement(Codec& c, uint32_t at)
{
    c.I32("placesByBase", at + 0x34);
    c.Aid("actorAsset", at + 0x38);
    c.Aid("randomActorAssets", at + 0x3C);
    c.Aid("strategyAsset", at + 0x40);
    c.Text("objectTypeName", at + 0x44, kNameBytes);
    c.Text("droneActionName", at + 0x84, kNameBytes);
    c.U32("droneIdleKind", at + 0xC4);
    c.U32("searchShapeId", at + 0xC8);
    c.Record("droneEffects", at + 0xD0, VisitActorEffects);
    c.Text("indicatorName", at + 0xEC, kNameBytes);
}

// Element type 7.
void VisitSoundElement(Codec& c, uint32_t at)
{
    c.U32("cue", at + 0x34);
    c.Text("sliderName", at + 0x38, kNameBytes);
    c.F32("pathValue", at + 0x78);
}

// Types 8 and 13, a cylinder and a box shape.
void VisitShapeElement(Codec& c, uint32_t at)
{
    c.U32("shapeFlags", at + 0x34);
    c.F32("radiusOrHalfWidth", at + 0x38);
    c.F32("heightOrHalfHeight", at + 0x3C);
    c.F32("halfDepth", at + 0x40);
    c.Text("objectTypeName", at + 0x44, kNameBytes);
    c.U8("shapeId", at + 0x84);
    c.U8("cameraMode", at + 0x85);
    c.U8("cameraDistanceKind", at + 0x86);
    c.U8("unk87", at + 0x87);
    c.U8("unk88", at + 0x88);
    c.U8("unk89", at + 0x89);
    c.U16("amount", at + 0x8A);
}

// Element type 11.
void VisitTownsfolkSpotElement(Codec& c, uint32_t at)
{
    c.U32("kind", at + 0x34);
    c.F32("width", at + 0x38);
    c.F32("depth", at + 0x3C);
    c.U32("unk40", at + 0x40);
    c.U32("maxUsers", at + 0x44);
}

// Element type 14.
void VisitObjectElement(Codec& c, uint32_t at)
{
    c.Aid("objectAsset", at + 0x34);
    c.I32("placesByBase", at + 0x38);
    c.Text("indicatorName", at + 0x3C, kNameBytes);
}

// Element type 18.
void VisitCollectableElement(Codec& c, uint32_t at)
{
    c.Aid("objectAsset", at + 0x34);
    c.U32("collectableId", at + 0x38);
}

// Element type 19.
void VisitPoleElement(Codec& c, uint32_t at)
{
    c.U8("kind", at + 0x34);
    c.U8("hasNoTopState", at + 0x35);
    c.F32("radius", at + 0x38);
    c.F32("maxRoundAngle", at + 0x3C);
}

// Element type 21.
void VisitCompetitorSpawnElement(Codec& c, uint32_t at)
{
    c.I32("spawnId", at + 0x34);
    c.Aid("blueprint", at + 0x38);
    c.Aid("firstAsset", at + 0x3C);
    c.Aid("firstStrategyAsset", at + 0x40);
    c.Aid("secondAsset", at + 0x44);
    c.Aid("secondStrategyAsset", at + 0x48);
    c.Aid("thirdAsset", at + 0x4C);
    c.Aid("thirdStrategyAsset", at + 0x50);
    c.Aid("miscAssetId", at + 0x54);
    c.I32("areaId", at + 0x58);
}

// Element type 22.
void VisitCheckpointElement(Codec& c, uint32_t at)
{
    c.F32("halfWidth", at + 0x34);
    c.F32("halfHeight", at + 0x38);
    c.I32("gateShape", at + 0x3C);
    c.I32("pointKind", at + 0x40);
    c.U32("pathPointType", at + 0x44);
    c.I32("group", at + 0x48);
    c.I32("nextGroup", at + 0x4C);
    c.F32("innerOffset", at + 0x50);
    c.F32("outerOffset", at + 0x54);
    c.F32("speedLimit", at + 0x58);
    c.U32("avatarBits", at + 0x5C);
    c.U32("propsTargetBits", at + 0x60);
    c.I32("usesAngles", at + 0x64);
}

// Element type 23.
void VisitVehicleBlockElement(Codec& c, uint32_t at)
{
    c.Aid("blockAsset", at + 0x34);
    c.I32("onlyOnRequest", at + 0x38);
    c.Text("indicatorName", at + 0x40, kNameBytes);
}

// Element type 24.
void VisitPropElement(Codec& c, uint32_t at)
{
    c.Aid("propAsset", at + 0x34);
    c.Aid("leftoverAsset", at + 0x38);
    c.U8("looseBlockCount", at + 0x3C);
    c.F32("destroyedStayTime", at + 0x40);
    c.U32("leftoverCount", at + 0x44);
    c.Text("indicatorName", at + 0x48, kNameBytes);
}

// Element type 25. Nothing reads its unk34, a small number.
void VisitCollectableArcElement(Codec& c, uint32_t at)
{
    c.I32("unk34", at + 0x34);
    c.F32("radius", at + 0x38);
    c.Aid("objectAssets", at + 0x48);
}

// Element type 28. Nothing reads its first two floats.
void VisitPortalElement(Codec& c, uint32_t at)
{
    c.F32("unk34", at + 0x34);
    c.F32("unk38", at + 0x38);
    c.Aid("portalAsset", at + 0x3C);
    c.Aid("level", at + 0x40);
    c.Aid("openingCutscene", at + 0x44);
    c.Text("gameFlagName", at + 0x48, kNameBytes);
    c.U32("requiredJiggies", at + 0x88);
    c.Aid("unk8C", at + 0x8C);
    c.Text("indicatorName", at + 0x90, kNameBytes);
}

// Element type 33.
void VisitBoltHeadElement(Codec& c, uint32_t at)
{
    c.Aid("boltHeadAsset", at + 0x34);
    c.Text("indicatorName", at + 0x38, kNameBytes);
    c.U8("boltHeadId", at + 0x78);
    c.F32("waitTime", at + 0x7C);
}

// Element type 34.
void VisitIndicatorElement(Codec& c, uint32_t at)
{
    c.Text("indicatorName", at + 0x34, kNameBytes);
    c.Aid("hologramModel", at + 0x74);
}

// Element type 35.
void VisitWeightSwitchElement(Codec& c, uint32_t at)
{
    c.Aid("switchAsset", at + 0x34);
    c.U8("switchId", at + 0x38);
    c.F32("requiredWeight", at + 0x3C);
}

// Element type 36.
void VisitComponentCrateElement(Codec& c, uint32_t at)
{
    c.Aid("crateAsset", at + 0x34);
    c.Aid("unk38", at + 0x38);
    c.Text("unlockFlagName", at + 0x3C, kNameBytes);
    c.Text("neededFlagName", at + 0x7C, kNameBytes);
    c.I32("modelVariation", at + 0xBC);
    c.U8("usesTint", at + 0xC0);
    c.U8("tintIndex", at + 0xC1);
    c.U8("setsModelValue17", at + 0xC2);
    c.Text("indicatorName", at + 0xC4, kNameBytes);
    c.Aid("riderAsset", at + 0x104);
    c.Text("riderLeftFlagName", at + 0x108, kNameBytes);
}

// Element type 37.
void VisitWarpPadElement(Codec& c, uint32_t at)
{
    c.Aid("objectAsset", at + 0x34);
    c.U32("padId", at + 0x38);
    c.U32("unk3C", at + 0x3C);
}

// Element type 38.
void VisitDialogEventElement(Codec& c, uint32_t at)
{
    c.Aid("dialogAsset", at + 0x34);
    c.F32("hearingRange", at + 0x38);
    c.F32("lifeTime", at + 0x3C);
    c.F32("interval", at + 0x40);
}

// Element type 39.
void VisitEnclosedAreaBoxElement(Codec& c, uint32_t at)
{
    c.U8("areaId", at + 0x34);
    c.U8("surfaceKind", at + 0x35);
    c.F32s("halfSize", at + 0x38, 3);
}

// Element type 40.
void VisitTightropeElement(Codec& c, uint32_t at)
{
    c.U32("hasNoTube", at + 0x34);
    c.Aid("tubeTexture", at + 0x38);
}

// Element type 41.
void VisitCylinderVolumeElement(Codec& c, uint32_t at)
{
    c.U8("unk34", at + 0x34);
    c.U32("kindBits", at + 0x38);
    c.F32("radius", at + 0x3C);
    c.F32("height", at + 0x40);
}

// Element type 42.
void VisitJinjoHouseElement(Codec& c, uint32_t at)
{
    c.U32("houseColor", at + 0x34);
    c.Text("tagName", at + 0x38, kNameBytes);
}

// Element type 43.
void VisitJinjoLockupElement(Codec& c, uint32_t at)
{
    c.Text("tagName", at + 0x34, kNameBytes);
    c.Aid("lockupDialog", at + 0x74);
}

// Element type 44.
void VisitTaggedObjectElement(Codec& c, uint32_t at)
{
    c.Aid("objectAsset", at + 0x34);
    c.Text("tagName", at + 0x38, kNameBytes);
}

// Element type 46, without a handler: the prop generator of game/scene_control_common.cpp throws from these, and
// the course controller reads the fields as CoursePropElement, whose lapBits at 0x50 is 0 in every asset.
void VisitCoursePropElement(Codec& c, uint32_t at)
{
    c.F32("velocityX", at + 0x34);
    c.F32("velocityY", at + 0x38);
    c.F32("velocityZ", at + 0x3C);
    c.F32("spawnChance", at + 0x40);
    c.Aid("spawnedAsset", at + 0x44);
    c.I32("unk4C", at + 0x4C);
}

// Element type 47.
void VisitFillerRegionElement(Codec& c, uint32_t at)
{
    c.U32("dialogIndex", at + 0x34);
    c.F32("width", at + 0x38);
    c.F32("depth", at + 0x3C);
    c.F32("height", at + 0x40);
    c.F32("fillMargin", at + 0x44);
    c.F32("spotMargin", at + 0x48);
    c.U32("maxPlaced", at + 0x4C);
    c.Aid("objectAssets", at + 0x50);
}

// Element type 48.
void VisitCourseAvatarElement(Codec& c, uint32_t at)
{
    c.Aid("objectAsset", at + 0x34);
    c.I32("modelVariant", at + 0x38);
    c.U32("isDisabled", at + 0x3C);
}

// Element type 49.
void VisitChanceObjectElement(Codec& c, uint32_t at)
{
    c.Aid("objectAsset", at + 0x34);
    c.F32("placeChance", at + 0x38);
    c.I32("needsAffordableItem", at + 0x3C);
}

// Types 9, 15, 27, 31, 45 and 50 have handlers, but no level holds one.
void VisitElement(Codec& c, uint32_t at)
{
    const uint32_t type = c.U16("type", at + 0x04);
    VisitHeader(c, at);
    if (type == 0 || type == 1 || type == 51)
        return;
    else if (type == 2)
        VisitGroupElement(c, at);
    else if (type == 3)
        c.I32("unk34", at + 0x34);
    else if (type == 12)
        c.I32("cameraPlaceId", at + 0x34);
    else if (type == 4)
        VisitPlayerSpawnElement(c, at);
    else if (type == 5)
        VisitAvatarElement(c, at);
    else if (type == 6)
        VisitActorElement(c, at);
    else if (type == 7)
        VisitSoundElement(c, at);
    else if (type == 8 || type == 13)
        VisitShapeElement(c, at);
    else if (type == 11)
        VisitTownsfolkSpotElement(c, at);
    else if (type == 14)
        VisitObjectElement(c, at);
    else if (type == 18)
        VisitCollectableElement(c, at);
    else if (type == 19)
        VisitPoleElement(c, at);
    else if (type == 21)
        VisitCompetitorSpawnElement(c, at);
    else if (type == 22)
        VisitCheckpointElement(c, at);
    else if (type == 23)
        VisitVehicleBlockElement(c, at);
    else if (type == 24)
        VisitPropElement(c, at);
    else if (type == 25)
        VisitCollectableArcElement(c, at);
    else if (type == 28)
        VisitPortalElement(c, at);
    else if (type == 30)
        c.Aid("effect", at + 0x34);
    else if (type == 33)
        VisitBoltHeadElement(c, at);
    else if (type == 34)
        VisitIndicatorElement(c, at);
    else if (type == 35)
        VisitWeightSwitchElement(c, at);
    else if (type == 36)
        VisitComponentCrateElement(c, at);
    else if (type == 37)
        VisitWarpPadElement(c, at);
    else if (type == 38)
        VisitDialogEventElement(c, at);
    else if (type == 39)
        VisitEnclosedAreaBoxElement(c, at);
    else if (type == 40)
        VisitTightropeElement(c, at);
    else if (type == 41)
        VisitCylinderVolumeElement(c, at);
    else if (type == 42)
        VisitJinjoHouseElement(c, at);
    else if (type == 43)
        VisitJinjoLockupElement(c, at);
    else if (type == 44)
        VisitTaggedObjectElement(c, at);
    else if (type == 46)
        VisitCoursePropElement(c, at);
    else if (type == 47)
        VisitFillerRegionElement(c, at);
    else if (type == 48)
        VisitCourseAvatarElement(c, at);
    else if (type == 49)
        VisitChanceObjectElement(c, at);
    else
        c.Fail("an element of a type no level had");
}
} // namespace

void VisitMarker(Codec& c, uint32_t at)
{
    const uint32_t end = at + c.Size();
    uint32_t element = at;
    c.BeginList("elements");
    while (c.Ok() && element < end)
    {
        c.BeginItem();
        const uint32_t size = c.U32("size", element);
        if (size < kHeaderBytes || size > end - element)
        {
            c.Fail("an element's size is out of range");
            return;
        }
        VisitElement(c, element);
        c.EndItem();
        element += size;
    }
    c.EndList();
}
} // namespace assets
