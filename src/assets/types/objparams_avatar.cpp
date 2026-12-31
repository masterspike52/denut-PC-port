#include "assets/types/objparams.h"

// The avatar classes: AvatarParams in game/objects.h, and the Entity...Params that follow it in game/avatar*.h.
namespace assets
{
namespace
{
void VisitCollectable(Codec& c, uint32_t at)
{
    VisitAvatarParams(c, at);
    c.I32("kind", at + 0x1C0);
    c.U32("index", at + 0x1C4);
    c.U32("noteCount", at + 0x1C8);
    c.U32("places", at + 0x1CC);
    c.Aid("firstDialog", at + 0x1D0);
    c.Text("dialogFlagName", at + 0x1D4, 0x40);
    c.Aid("nearEffect", at + 0x214);
    c.Aid("collectedEffect", at + 0x218);
}

void VisitAchievementUnlocker(Codec& c, uint32_t at)
{
    VisitAvatarParams(c, at);
    c.Text("objectTypeName", at + 0x1C0, 0x40);
    c.I32("achievement", at + 0x200);
    c.F32("reach", at + 0x204);
}

void VisitAirGate(Codec& c, uint32_t at)
{
    VisitAvatarParams(c, at);
    c.I32("trailCount", at + 0x1C0);
    c.I32("isRectangle", at + 0x1C4);
    c.F32("radius", at + 0x1C8);
    c.F32("halfHeight", at + 0x1CC);
    c.F32("trailSize", at + 0x1D0);
    c.F32("trailSpeed", at + 0x1D4);
    c.Aid("middlePicture", at + 0x1D8);
    c.Aid("middleTexture", at + 0x1DC);
    c.Aid("firstTrailTexture", at + 0x1E0);
    c.Aid("secondTrailTexture", at + 0x1E4);
}

void VisitBall(Codec& c, uint32_t at)
{
    VisitAvatarParams(c, at);
    c.I32("makesNoBody", at + 0x1C0);
    c.I32("usesModelRadius", at + 0x1C4);
    c.F32("radius", at + 0x1C8);
    c.F32("angularDamping", at + 0x1CC);
    c.I32("isInObjectGrid", at + 0x1D0);
    c.I32("isBodyCentred", at + 0x1D4);
    c.F32("restLinearDamping", at + 0x1D8);
    c.F32("dampedSpeed", at + 0x1DC);
    c.F32("waterDrag", at + 0x1E0);
    c.I32("hoversUntilTouched", at + 0x1E4);
    c.I32("floatsAtHeight", at + 0x1E8);
    c.F32("floatHeight", at + 0x1EC);
    c.F32("floatDistance", at + 0x1F0);
    c.F32("floatSpeed", at + 0x1F4);
    c.F32("floatTime", at + 0x1F8);
}

void VisitMudMonster(Codec& c, uint32_t at)
{
    VisitBall(c, at);
    c.Aid("landAnimation", at + 0x1FC);
    c.Aid("waterAnimation", at + 0x200);
}

// The game never reads unk1C8.
void VisitCactus(Codec& c, uint32_t at)
{
    VisitAvatarParams(c, at);
    c.F32("upTime", at + 0x1C0);
    c.F32("maxImpact", at + 0x1C4);
    c.F32("unk1C8", at + 0x1C8);
    c.F32("fastestRiseTime", at + 0x1CC);
    c.Aid("riseCue", at + 0x1D0);
    c.Aid("fallCue", at + 0x1D4);
    c.Aid("topCue", at + 0x1D8);
}

void VisitLoggo(Codec& c, uint32_t at)
{
    VisitAvatarParams(c, at);
    c.Text("openForTypeName", at + 0x1C0, 0x40);
    c.F32("reachLength", at + 0x200);
    c.F32("reachRadius", at + 0x204);
    c.F32("doorSpeed", at + 0x208);
    c.F32("doorTime", at + 0x20C);
}

void VisitTargetzan(Codec& c, uint32_t at)
{
    VisitAvatarParams(c, at);
    c.F32("riseTime", at + 0x1C0);
    c.F32("sinkTime", at + 0x1C4);
    c.F32("aimTime", at + 0x1C8);
    c.F32("spitTime", at + 0x1CC);
    c.F32("riseHeight", at + 0x1D0);
    c.F32("spitSpeed", at + 0x1D4);
    c.Aid("spitAsset", at + 0x1D8);
    c.U8("unk1DC", at + 0x1DC);
    c.U32("maxSpitCount", at + 0x1E0);
}

// The game never reads unk1D0.
void VisitBlimp(Codec& c, uint32_t at)
{
    VisitAvatarParams(c, at);
    c.F32s("ropeAttachPoint", at + 0x1C0, 3);
    c.Aid("ropeParams", at + 0x1CC);
    c.Aid("unk1D0", at + 0x1D0);
    c.F32("ropeLength", at + 0x1D4);
}

void VisitBlocker(Codec& c, uint32_t at)
{
    VisitAvatarParams(c, at);
    c.Text("objectTypeName", at + 0x1C0, 0x40);
}

// The jiggy tamperer's and the laser gate's.
void VisitFlagAvatar(Codec& c, uint32_t at)
{
    VisitAvatarParams(c, at);
    c.Text("gameFlagName", at + 0x1C0, 0x40);
}

void VisitBoltHead(Codec& c, uint32_t at)
{
    VisitAvatarParams(c, at);
    c.I32("kind", at + 0x1C0);
    c.U8("id", at + 0x1C4);
    c.Text("indicatorName", at + 0x1C5, 0x40);
    c.F32("waitTime", at + 0x208);
}

void VisitBreakableMonitor(Codec& c, uint32_t at)
{
    VisitAvatarParams(c, at);
    c.Aid("bodyAsset", at + 0x1C0);
    c.I32("requiredPartCount", at + 0x1C4);
    c.U32("regionId", at + 0x1C8);
}

void VisitContactDetector(Codec& c, uint32_t at)
{
    VisitAvatarParams(c, at);
    c.F32("inactiveDelay", at + 0x1C0);
    c.F32("reportInterval", at + 0x1C4);
    c.U32("contactKind", at + 0x1C8);
    c.Text("driverTagName", at + 0x1CC, 0x40);
    c.I32("unk20C", at + 0x20C);
    c.I32("snapsToLevelShape", at + 0x210);
    c.Aid("contactCue", at + 0x214);
    c.F32("cueInterval", at + 0x218);
    c.F32("cueImpulse", at + 0x21C);
}

void VisitBugZapper(Codec& c, uint32_t at)
{
    VisitAvatarParams(c, at);
    c.F32("boxSizeX", at + 0x1C0);
    c.F32("boxSizeY", at + 0x1C4);
    c.F32("boxSizeZ", at + 0x1C8);
    c.Text("zappedTypeName", at + 0x1CC, 0x40);
    c.F32("zapTime", at + 0x20C);
    c.I32("slotCount", at + 0x210);
}

void VisitBrightnessControlUnit(Codec& c, uint32_t at)
{
    VisitAvatarParams(c, at);
    c.F32("brightnessChange", at + 0x1C0);
    c.U32("initialColour", at + 0x1C4);
}

void VisitConsoleAccessHatch(Codec& c, uint32_t at)
{
    VisitAvatarParams(c, at);
    c.U32("challengeBits", at + 0x1C0);
    c.F32s("movedPosition", at + 0x1C4, 3);
}

void VisitFlubberSponge(Codec& c, uint32_t at)
{
    VisitAvatarParams(c, at);
    c.F32("ropeLength", at + 0x1C0);
    c.F32("challengeRopeLength", at + 0x1C4);
    c.F32("respawnDepth", at + 0x1C8);
    c.F32("calloutRange", at + 0x1CC);
    c.F32("releaseForce", at + 0x1D0);
    c.U32("challengeBits", at + 0x1D4);
    c.F32("unk1D8", at + 0x1D8);
    c.F32s("ropeAnchorOnMount", at + 0x1DC, 3);
    c.F32s("ropeAnchorOnSponge", at + 0x1E8, 3);
    c.F32("unk1F4", at + 0x1F4);
    c.Aid("ropeAsset", at + 0x1F8);
    c.Aid("mountAsset", at + 0x1FC);
    c.Aid("spongeAsset", at + 0x200);
}

void VisitFlubberSpongeSponge(Codec& c, uint32_t at)
{
    VisitAvatarParams(c, at);
    c.F32("fillTime", at + 0x1C0);
    c.U32("fullColour", at + 0x1C4);
}

// The game never reads unk1C0 and unk1CC.
void VisitFlubberUnit(Codec& c, uint32_t at)
{
    VisitAvatarParams(c, at);
    c.F32s("unk1C0", at + 0x1C0, 3);
    c.Text("unk1CC", at + 0x1CC, 0x40);
    c.I32("startsWithTablet", at + 0x20C);
    c.Aid("tabletAsset", at + 0x210);
}

void VisitFlubberFall(Codec& c, uint32_t at)
{
    VisitAvatarParams(c, at);
    c.F32s("halfExtents", at + 0x1C0, 3);
    c.F32s("boxOffset", at + 0x1CC, 3);
}

void VisitCreatorLocator(Codec& c, uint32_t at)
{
    VisitAvatarParams(c, at);
    c.U32("challengeBits", at + 0x1C0);
    c.Aid("iconTexture", at + 0x1C4);
    c.Aid("blueprint", at + 0x1C8);
    c.I32("levelShape", at + 0x1CC);
    c.F32("holdTime", at + 0x1D0);
}

// The game never reads unk1D4.
void VisitLift(Codec& c, uint32_t at)
{
    VisitAvatarParams(c, at);
    c.F32("travel", at + 0x1C0);
    c.F32("travelTime", at + 0x1C4);
    c.F32("waitTime", at + 0x1C8);
    c.F32("motorDamping", at + 0x1CC);
    c.F32("motorStrength", at + 0x1D0);
    c.F32("unk1D4", at + 0x1D4);
    c.Aid("moveCue", at + 0x1D8);
    c.Aid("stopCue", at + 0x1DC);
    c.Aid("animation", at + 0x1E0);
}

void VisitSpinningDisk(Codec& c, uint32_t at)
{
    VisitAvatarParams(c, at);
    c.F32s("actSpeeds", at + 0x1C0, 7);
    c.Aid("cue", at + 0x1DC);
}

void VisitIncidentalSwarm(Codec& c, uint32_t at)
{
    VisitAvatarParams(c, at);
    c.I32("memberCount", at + 0x1C0);
    c.F32s("sizeRange", at + 0x1C4, 2);
    c.F32s("stepRange", at + 0x1CC, 2);
    c.F32("swarmRadius", at + 0x1D4);
    c.F32("turnShare", at + 0x1D8);
    c.F32s("turnSpeedRange", at + 0x1DC, 2);
    c.F32("centreMoveInterval", at + 0x1E4);
    c.F32("centreMoveVariation", at + 0x1E8);
    c.I32("unk1EC", at + 0x1EC);
    c.F32("unk1F0", at + 0x1F0);
}

void VisitNuttyAcresBomb(Codec& c, uint32_t at)
{
    VisitAvatarParams(c, at);
    c.Aid("tickCue", at + 0x1C0);
    c.F32("explosionStartRadius", at + 0x1C4);
    c.F32("explosionEndRadius", at + 0x1C8);
    c.F32("explosionTime", at + 0x1CC);
    c.F32("explosionEndStrength", at + 0x1D0);
    c.F32("explosionStartStrength", at + 0x1D4);
    c.Text("damageRowName", at + 0x1D8, 0x40);
    c.F32("tickSpeedUpTime", at + 0x218);
}

void VisitCoconutCocoon(Codec& c, uint32_t at)
{
    VisitAvatarParams(c, at);
    c.U32("unk1C0", at + 0x1C0);
    c.F32("unk1C4", at + 0x1C4);
    c.F32("reachRadius", at + 0x1C8);
    c.F32("reachLength", at + 0x1CC);
    c.F32("suckTime", at + 0x1D0);
    c.F32("unk1D4", at + 0x1D4);
    c.F32("coneCosine", at + 0x1D8);
    c.F32("knockLooseImpact", at + 0x1DC);
    c.Aid("knockLooseCue", at + 0x1E0);
    c.List("suckedTypeNames", at + 0x1E4, 5, 0x40, VisitParamsName);
    c.U8("needsClearPath", at + 0x324);
    c.U8("spinsTargets", at + 0x325);
    c.U8("isFixed", at + 0x326);
    c.U8("startsOn", at + 0x327);
}

void VisitFireball(Codec& c, uint32_t at)
{
    VisitAvatarParams(c, at);
    c.I32("challengeKind", at + 0x1C0);
    c.U32("challengeBits", at + 0x1C4);
    c.I32("startsHot", at + 0x1C8);
    c.F32("waterChangeTime", at + 0x1CC);
    c.F32("liquidHitChangeTime", at + 0x1D0);
    c.F32("freezeChangeTime", at + 0x1D4);
    c.F32("flamesChangeTime", at + 0x1D8);
    c.F32("breathChangeTime", at + 0x1DC);
    c.F32("burnOutTime", at + 0x1E0);
    c.F32("recoverTime", at + 0x1E4);
    c.U32("hotColour", at + 0x1E8);
    c.F32("unk1EC", at + 0x1EC);
    c.U32("coldColour", at + 0x1F0);
    c.F32("glowStrength", at + 0x1F4);
    c.F32("colourScale", at + 0x1F8);
    c.F32("pulseTime", at + 0x1FC);
    c.I32("endsWhenCold", at + 0x200);
    c.I32("staysOnceCollected", at + 0x204);
    c.U32("unk208", at + 0x208);
    c.Aid("indicatorAsset", at + 0x20C);
}

void VisitMrPatch(Codec& c, uint32_t at)
{
    VisitAvatarParams(c, at);
    c.Aid("tieAsset", at + 0x1C0);
    c.I32("isBanjolands", at + 0x1C4);
    c.U8("maxHits", at + 0x1C8);
    c.F32("unk1CC", at + 0x1CC);
    c.F32("patchStrength", at + 0x1D0);
    c.U32("minPatchesGone", at + 0x1D4);
    c.U32("maxSpawned", at + 0x1D8);
    c.F32("spawnInterval", at + 0x1DC);
    c.F32("fullLocatorScale", at + 0x1E0);
    c.F32("emptyLocatorScale", at + 0x1E4);
    c.Aid("patchGoneCue", at + 0x1E8);
    c.Aid("spawnedAsset", at + 0x1EC);
    c.I32("pathGroup", at + 0x1F0);
    c.Aid("companionAsset", at + 0x1F4);
    c.F32("restLinearDamping", at + 0x204);
    c.F32("restAngularDamping", at + 0x208);
}

// ChallengesParams in game/garage_update.h.
void VisitChallenges(Codec& c, uint32_t at)
{
    c.Aids("fallbackBlueprints", at, 2);
    c.Aid("locText", at + 0x08);
    c.Aid("unk0C", at + 0x0C);
    c.Aid("paintSets", at + 0x10);
    c.Aid("blockSpawnEffect", at + 0x14);
    c.Aid("takeBackEffect", at + 0x18);
    c.Aid("showsBlockGoal", at + 0x1C);
    c.Aid("blueprintSpawnEffect", at + 0x20);
    c.I32s("garageSize", at + 0x24, 3);
    c.Aid("hints", at + 0x30);
    c.Aid("firstVisitDialog", at + 0x34);
    c.Aid("secondVisitDialog", at + 0x38);
    c.Aid("tutorials", at + 0x3C);
    c.Aids("firstPageCutscenes", at + 0x40, 5);
    c.Aids("secondPageCutscenes", at + 0x54, 5);
    c.Aids("cues", at + 0x68, 4);
    c.F32("cueVolume", at + 0x78);
}

void VisitPitStop(Codec& c, uint32_t at)
{
    VisitAvatarParams(c, at);
    c.Record("garageParams", at + 0x1C0, VisitChallenges);
    c.Record("editorParams", at + 0x23C, VisitParamsEditor);
}

void VisitPortal(Codec& c, uint32_t at)
{
    VisitAvatarParams(c, at);
    c.Aid("level", at + 0x1C0);
    c.Aid("openingCutscene", at + 0x1C4);
    c.Text("gameFlagName", at + 0x1C8, 0x40);
    c.U32("requiredJiggies", at + 0x208);
    c.U32("unk20C", at + 0x20C);
    c.Text("indicatorName", at + 0x210, 0x40);
    c.F32s("phantomSize", at + 0x250, 3);
    c.I32("isFrontOnly", at + 0x25C);
    c.F32("digitHeight", at + 0x260);
    c.Aid("fullContainerDialog", at + 0x264);
    c.Aid("openedDialog", at + 0x268);
    c.Aids("openingAndActCues", at + 0x26C, 7);
}

void VisitProjectile(Codec& c, uint32_t at)
{
    VisitAvatarParams(c, at);
    c.F32("explosionStartRadius", at + 0x1C0);
    c.F32("explosionEndRadius", at + 0x1C4);
    c.F32("explosionTime", at + 0x1C8);
    c.Text("damageRowName", at + 0x1CC, 0x40);
    c.F32("damageScale", at + 0x20C);
    c.F32("multiplayerDamageScale", at + 0x210);
    c.F32("flightTime", at + 0x214);
    c.F32("flightSpeed", at + 0x218);
    c.F32("waterSpeed", at + 0x21C);
    c.F32("splashSize", at + 0x220);
    c.F32("unk224", at + 0x224);
    c.U32("firedFrom", at + 0x240);
    c.U32("firingBlock", at + 0x244);
    c.I32("usesNetObject", at + 0x248);
    c.I32("skipsNetTransform", at + 0x24C);
    c.I32("aimsAtLaunch", at + 0x250);
    c.F32("aimRange", at + 0x254);
    c.F32("fullAimAngleScale", at + 0x258);
    c.F32("aimAngle", at + 0x25C);
}

// The liquid squirter's shares its init step, 0x82413908.
void VisitProjectileEgg(Codec& c, uint32_t at)
{
    VisitProjectile(c, at);
    c.F32("radius", at + 0x260);
}

void VisitProjectileEmp(Codec& c, uint32_t at)
{
    VisitProjectile(c, at);
    c.F32("empDuration", at + 0x260);
    c.Aid("cue", at + 0x264);
}

void VisitProjectileCitrusSlick(Codec& c, uint32_t at)
{
    VisitProjectile(c, at);
    c.F32("unk264", at + 0x264);
    c.F32("slipTime", at + 0x268);
    c.F32("gripLeft", at + 0x26C);
}

void VisitProjectileClockworkKazooie(Codec& c, uint32_t at)
{
    VisitProjectile(c, at);
    c.F32s("flightSettings", at + 0x260, 6);
    c.F32("turnRate", at + 0x278);
    c.F32("unk27C", at + 0x27C);
}

void VisitProjectileFreezeezy(Codec& c, uint32_t at)
{
    VisitProjectile(c, at);
    c.Aid("trailAsset", at + 0x260);
    c.F32("freezeTime", at + 0x264);
    c.F32("refreezeDelay", at + 0x268);
}

void VisitProjectileGrenade(Codec& c, uint32_t at)
{
    VisitProjectile(c, at);
    c.I32("maxBounces", at + 0x260);
}

void VisitProjectileGruntbotSpawner(Codec& c, uint32_t at)
{
    VisitProjectile(c, at);
    c.Aids("objectAssets", at + 0x260, 10);
}

void VisitProjectileLaser(Codec& c, uint32_t at)
{
    VisitProjectile(c, at);
    c.F32("maxLength", at + 0x260);
    c.F32("burnTime", at + 0x264);
}

// The game never reads unk260 and unk2B4.
void VisitProjectileRustbin(Codec& c, uint32_t at)
{
    VisitProjectile(c, at);
    c.F32("unk260", at + 0x260);
    c.F32("breakThreshold", at + 0x264);
    c.F32("endBreakThreshold", at + 0x268);
    c.F32("thresholdTime", at + 0x26C);
    c.F32("rustDamageInterval", at + 0x270);
    c.Text("rustDamageRowName", at + 0x274, 0x40);
    c.F32("unk2B4", at + 0x2B4);
    c.Aid("rustCue", at + 0x2B8);
    c.Aid("stuckCue", at + 0x2BC);
    c.Aid("stickCue", at + 0x2C0);
}

// The game never reads unk260.
void VisitProjectileTorpedile(Codec& c, uint32_t at)
{
    VisitProjectile(c, at);
    c.Aid("unk260", at + 0x260);
    c.F32("turnRate", at + 0x264);
    c.F32("seekRange", at + 0x268);
}

void VisitProjectileWeldarsBreath(Codec& c, uint32_t at)
{
    VisitProjectile(c, at);
    c.F32("startRadius", at + 0x260);
    c.F32("endRadius", at + 0x264);
    c.F32("burnTime", at + 0x268);
    c.F32("explosionGrowth", at + 0x26C);
}

void VisitCrane(Codec& c, uint32_t at)
{
    VisitAvatarParams(c, at);
    c.Aid("cargoAsset", at + 0x1C0);
    c.Aid("parentAsset", at + 0x1C4);
    c.Aid("attachmentAsset", at + 0x1C8);
    c.Text("doneFlagName", at + 0x1CC, 0x40);
    c.Text("holdingFlagName", at + 0x20C, 0x40);
    c.Text("replacementTypeName", at + 0x24C, 0x40);
    c.U8("unk28C", at + 0x28C);
    c.U8("maxTurns", at + 0x28D);
    c.F32("reachHalfWidth", at + 0x290);
    c.F32("reachDepth", at + 0x294);
    c.Aid("moveCutscene", at + 0x298);
    c.Aid("releaseCutscene", at + 0x29C);
}

void VisitCraneSmall(Codec& c, uint32_t at)
{
    VisitAvatarParams(c, at);
    c.Text("crateTypeName", at + 0x1C0, 0x40);
    c.Text("unk200", at + 0x200, 0x40);
    c.Aid("moveCutscene", at + 0x240);
    c.Aid("releaseCutscene", at + 0x244);
    c.Aid("attachmentAsset", at + 0x248);
    c.Text("attachmentName", at + 0x24C, 0x20);
    c.U8("maxTurns", at + 0x26C);
}

void VisitGhostCharacter(Codec& c, uint32_t at)
{
    VisitAvatarParams(c, at);
    c.F32s("seatOffset", at + 0x1C0, 3);
    c.Aid("leaveScript", at + 0x1CC);
    c.U32("leftFlag", at + 0x1D0);
    c.U32("seat", at + 0x1D4);
}

void VisitJiggyBankFlag(Codec& c, uint32_t at)
{
    c.U8("boltHeadId", at);
    c.Text("jiggyFlagName", at + 0x01, 0x40);
}

// The game never reads unk414.
void VisitJiggyBank(Codec& c, uint32_t at)
{
    VisitAvatarParams(c, at);
    c.Text("bankedTypeName", at + 0x1C0, 0x40);
    c.F32("reachRadius", at + 0x200);
    c.F32("reachDepth", at + 0x204);
    c.F32("bankDistance", at + 0x208);
    c.U32("maxShownJiggies", at + 0x20C);
    c.Aid("jiggyAsset", at + 0x210);
    c.Aids("digitModels", at + 0x214, 10);
    c.List("boltHeadJiggies", at + 0x23C, 6, 0x41, VisitJiggyBankFlag);
    c.Aid("boltHeadCutscene", at + 0x3C4);
    c.Aid("boltHeadLockedScript", at + 0x3C8);
    c.Aid("boltHeadScript", at + 0x3CC);
    c.Text("boltHeadFlagName", at + 0x3D0, 0x40);
    c.Aid("endingCutscene", at + 0x410);
    c.Aid("unk414", at + 0x414);
}

void VisitJigOVend(Codec& c, uint32_t at)
{
    VisitAvatarParams(c, at);
    c.Text("unk1C0", at + 0x1C0, 0x40);
    c.Text("counterName", at + 0x200, 0x40);
    c.F32("jiggyLifetime", at + 0x240);
    c.F32("jiggySpeed", at + 0x244);
    c.Aid("jiggyAsset", at + 0x248);
    c.Aids("digitModels", at + 0x24C, 10);
    c.Aid("modelTexture", at + 0x274);
    c.Aid("readyCutscene", at + 0x278);
    c.Text("readyFlagName", at + 0x27C, 0x40);
    c.Aid("heldScript", at + 0x2BC);
    c.Text("heldFlagName", at + 0x2C0, 0x40);
    c.F32("nearDistance", at + 0x300);
    c.Aid("nearScript", at + 0x304);
    c.Text("nearFlagName", at + 0x308, 0x40);
}

void VisitLockup(Codec& c, uint32_t at)
{
    VisitAvatarParams(c, at);
    c.Text("unk1C0", at + 0x1C0, 0x40);
    c.Aid("minjoDialog", at + 0x200);
}

void VisitLOGsPalaceEntry(Codec& c, uint32_t at)
{
    c.Text("gameFlagName", at, 0x40);
    c.Aid("objectAsset", at + 0x40);
    c.Aid("enoughJiggiesDialog", at + 0x44);
    c.U32("requiredJiggies", at + 0x48);
}

void VisitLOGsPalace(Codec& c, uint32_t at)
{
    VisitAvatarParams(c, at);
    c.List("stages", at + 0x1C0, 5, 0x4C, VisitLOGsPalaceEntry);
}

// ActorSpawnEffects in game/entity.h.
void VisitGenerated(Codec& c, uint32_t at)
{
    c.Aids("particles", at, 3);
    c.U32("soundCue", at + 0x0C);
    c.I32("gridKind", at + 0x10);
    c.F32("gridSpread", at + 0x14);
    c.F32("gridWindow", at + 0x18);
}

void VisitActorGenerator(Codec& c, uint32_t at)
{
    VisitAvatarParams(c, at);
    c.U32("maxActors", at + 0x1C0);
    c.I32("replacesGone", at + 0x1C4);
    c.U32("actorTypeBits", at + 0x1C8);
    c.F32("firstDelay", at + 0x1CC);
    c.F32("spawnInterval", at + 0x1D0);
    c.F32("spawnIntervalVariation", at + 0x1D4);
    c.I32("waitsForObject", at + 0x1D8);
    c.Text("awaitedTypeName", at + 0x1DC, 0x40);
    c.F32("awaitedDistance", at + 0x21C);
    c.I32("awaitsOnlyFirst", at + 0x220);
    c.I32("waitsForCounter", at + 0x224);
    c.Text("counterName", at + 0x228, 0x40);
    c.U32("counterTarget", at + 0x268);
    c.Aid("actorAsset", at + 0x26C);
    c.Aid("actorExtraAsset", at + 0x270);
    c.I32("picksFromList", at + 0x274);
    c.Aid("actorListAsset", at + 0x278);
    c.Text("droneActionName", at + 0x27C, 0x40);
    c.Record("appearance", at + 0x2BC, VisitGenerated);
    c.F32s("push", at + 0x2D8, 3);
    c.F32("pushVariation", at + 0x2E4);
    c.F32("maxPushTurn", at + 0x2E8);
    c.F32("blockerHeight", at + 0x2EC);
    c.F32("blockerRadius", at + 0x2F0);
    c.F32("minBlockerInterval", at + 0x2F4);
    c.F32("maxBlockerInterval", at + 0x2F8);
}

void VisitPoliceSpawner(Codec& c, uint32_t at)
{
    VisitActorGenerator(c, at);
    c.I32("spawnsSergeant", at + 0x2FC);
    c.U16("timesOfDay", at + 0x300);
}

void VisitSafeHouse(Codec& c, uint32_t at)
{
    VisitAvatarParams(c, at);
    c.Text("openFlagName", at + 0x1C0, 0x40);
    c.Text("unlockFlagName", at + 0x200, 0x40);
    c.U32("progressBit", at + 0x240);
    c.Text("numberCounterName", at + 0x244, 0x40);
    c.Aid("openCutscene", at + 0x284);
    c.Aid("lockedDialog", at + 0x288);
    c.Aid("numberDialog", at + 0x28C);
}

void VisitWarpPad(Codec& c, uint32_t at)
{
    VisitAvatarParams(c, at);
    c.I32("padId", at + 0x1C0);
    c.F32("phantomHeight", at + 0x1C8);
    c.F32("phantomHalfWidth", at + 0x1CC);
    c.Aids("dialogs", at + 0x1D0, 3);
}

// The game never reads unk1C0.
void VisitSpecospy(Codec& c, uint32_t at)
{
    VisitAvatarParams(c, at);
    c.F32("unk1C0", at + 0x1C0);
    c.F32("unk1C4", at + 0x1C4);
    c.F32("unk1C8", at + 0x1C8);
    c.F32("unk1CC", at + 0x1CC);
    c.F32("unk1D0", at + 0x1D0);
    c.F32("unk1D4", at + 0x1D4);
}

void VisitSphereDock(Codec& c, uint32_t at)
{
    VisitAvatarParams(c, at);
    c.Aid("ballParams", at + 0x1C0);
    c.Text("ballTypeName", at + 0x1C4, 0x40);
    c.Text("gameFlagName", at + 0x204, 0x40);
    c.Aid("cutscene", at + 0x244);
    c.Aid("doneScript", at + 0x248);
    c.Aid("doneShape", at + 0x24C);
    c.Aid("carrierShape", at + 0x250);
    c.Aid("modelTexture", at + 0x254);
}

void VisitDumpster(Codec& c, uint32_t at)
{
    VisitAvatarParams(c, at);
    c.F32s("boxSize", at + 0x1C0, 3);
    c.Text("wantedTypeName", at + 0x1CC, 0x40);
    c.F32("maxSpeed", at + 0x20C);
}

void VisitFloatberrySeed(Codec& c, uint32_t at)
{
    VisitAvatarParams(c, at);
    c.I32("initialState", at + 0x1C0);
    c.I32("startsHot", at + 0x1C4);
    c.F32("waterChangeTime", at + 0x1C8);
    c.F32("liquidHitChangeTime", at + 0x1CC);
    c.F32("flamesChangeTime", at + 0x1D0);
    c.F32("breathChangeTime", at + 0x1D4);
    c.F32("burnOutTime", at + 0x1D8);
    c.F32("selfHeatTime", at + 0x1DC);
    c.F32("recoverTime", at + 0x1E0);
    c.I32("hotColour", at + 0x1E4);
    c.F32("unk1E8", at + 0x1E8);
    c.I32("coldColour", at + 0x1EC);
    c.F32("glowStrength", at + 0x1F0);
    c.F32("coldScale", at + 0x1F4);
    c.F32("hotScale", at + 0x1F8);
    c.F32("pulseTime", at + 0x1FC);
    c.I32("endsWhenCold", at + 0x200);
    c.I32("isDoneWhenHot", at + 0x204);
    c.I32("staysOnceCollected", at + 0x208);
    c.F32("floatHeight", at + 0x20C);
    c.F32("floatHeightRange", at + 0x210);
    c.F32("freeingDamage", at + 0x214);
}

// The game never reads unk1C4.
void VisitFlowerHead(Codec& c, uint32_t at)
{
    VisitAvatarParams(c, at);
    c.F32("openDelay", at + 0x1C0);
    c.Aid("unk1C4", at + 0x1C4);
}

void VisitFungusBall(Codec& c, uint32_t at)
{
    VisitAvatarParams(c, at);
    c.I32("startsActive", at + 0x1C0);
    c.I32("unk1C4", at + 0x1C4);
    c.F32("unk1C8", at + 0x1C8);
    c.F32("maxAddedMass", at + 0x1CC);
    c.F32("maxMassHeight", at + 0x1D0);
    c.F32("burstHeight", at + 0x1D4);
}

// The game copies unk1C4 into the entity and never reads it there.
void VisitLiquidSquirter(Codec& c, uint32_t at)
{
    VisitAvatarParams(c, at);
    c.Aid("projectileAsset", at + 0x1C0);
    c.F32s("unk1C4", at + 0x1C4, 16);
    c.U8("switchId", at + 0x204);
}

void VisitButton(Codec& c, uint32_t at)
{
    VisitAvatarParams(c, at);
    c.Aid("spawnedAsset", at + 0x1C0);
    c.F32("stayInTime", at + 0x1C4);
    c.F32("travel", at + 0x1C8);
    c.U8("switchId", at + 0x1CC);
    c.I32("tellsOnlySpawned", at + 0x1D0);
    c.F32("requiredPush", at + 0x1D4);
}

void VisitRotator(Codec& c, uint32_t at)
{
    VisitAvatarParams(c, at);
    c.F32("turnSpeed", at + 0x1C0);
}

void VisitTimedGate(Codec& c, uint32_t at)
{
    VisitAvatarParams(c, at);
    c.U8("levelShape", at + 0x1C0);
    c.Aid("cutscene", at + 0x1C4);
    c.F32("waterDownTime", at + 0x1C8);
    c.I32("waterId", at + 0x1CC);
    c.F32("waterDrop", at + 0x1D0);
    c.F32("waterDropTime", at + 0x1D4);
    c.F32("gateRise", at + 0x1D8);
    c.Text("openFlagName", at + 0x1DC, 0x40);
    c.Text("startOpenFlagName", at + 0x21C, 0x40);
    c.Aid("openScript", at + 0x25C);
    c.Aid("waterDropScript", at + 0x260);
    c.Aid("waterBackScript", at + 0x264);
    c.Aid("shutDialog", at + 0x268);
}

void VisitWaterDetector(Codec& c, uint32_t at)
{
    VisitAvatarParams(c, at);
    c.F32("currentStrength", at + 0x1C0);
    c.F32("currentRadius", at + 0x1C4);
    c.F32("currentTime", at + 0x1C8);
}

void VisitHurdle(Codec& c, uint32_t at)
{
    VisitAvatarParams(c, at);
    c.F32("riseTime", at + 0x1C0);
    c.F32("sinkTime", at + 0x1C4);
    c.F32("riseHeight", at + 0x1C8);
}

void VisitWeightSwitch(Codec& c, uint32_t at)
{
    VisitAvatarParams(c, at);
    c.I32("requiredWeight", at + 0x1C0);
    c.U8("switchId", at + 0x1C4);
    c.U8("modelValueSlot", at + 0x1C5);
    c.U8("modelValue", at + 0x1C6);
    c.U8("staysDown", at + 0x1C7);
    c.F32("unk1C8", at + 0x1C8);
    c.F32("unk1CC", at + 0x1CC);
    c.F32("unk1D0", at + 0x1D0);
    c.F32("unk1D4", at + 0x1D4);
    c.F32("minDownTime", at + 0x1D8);
    c.F32("unk1DC", at + 0x1DC);
    c.F32("startHeight", at + 0x1E0);
    c.F32("travelDown", at + 0x1E4);
    c.F32("springDamping", at + 0x1E8);
    c.Aid("placedAsset", at + 0x1EC);
    c.Aid("badge", at + 0x1F0);
    c.Text("indicatorName", at + 0x1F4, 0x40);
}

void VisitDartboardPlatform(Codec& c, uint32_t at)
{
    VisitAvatarParams(c, at);
    c.F32("moveTime", at + 0x1C0);
    c.F32("platformRise", at + 0x1C4);
    c.F32("wreathRise", at + 0x1C8);
    c.F32("fullRise", at + 0x1CC);
    c.F32("maxTip", at + 0x1D0);
    c.U32("platformChallengeGroups", at + 0x1D4);
    c.U32("wreathChallengeGroups", at + 0x1D8);
    c.U32("fullChallengeGroups", at + 0x1DC);
    c.Aid("standInAsset", at + 0x1E0);
    c.Aid("raisedAsset", at + 0x1E4);
}

void VisitHoop(Codec& c, uint32_t at)
{
    VisitAvatarParams(c, at);
    c.F32("moveTime", at + 0x1C0);
    c.F32("risePerPoint", at + 0x1C4);
    c.F32("maxRise", at + 0x1C8);
    c.F32("riseDelay", at + 0x1CC);
    c.F32("scoreRadius", at + 0x1D0);
    c.F32("scoreLength", at + 0x1D4);
    c.Text("ballTypeName", at + 0x1D8, 0x40);
    c.Aid("hoverCue", at + 0x218);
    c.Aid("riseCue", at + 0x21C);
}

// The game never reads unk20C and unk210.
void VisitPizzaStall(Codec& c, uint32_t at)
{
    VisitAvatarParams(c, at);
    c.Text("unk1C0", at + 0x1C0, 0x40);
    c.F32("pizzaSpeed", at + 0x200);
    c.Aid("pizzaAsset", at + 0x204);
    c.U32("maxPizzas", at + 0x208);
    c.Aid("unk20C", at + 0x20C);
    c.F32("unk210", at + 0x210);
}

void VisitRostrum(Codec& c, uint32_t at)
{
    VisitAvatarParams(c, at);
    c.F32s("boxSize", at + 0x1C0, 3);
    c.Text("standerTypeName", at + 0x1CC, 0x40);
    c.F32("placeRange", at + 0x20C);
    c.F32("placeHeightRange", at + 0x210);
    c.F32("maxStandSpeed", at + 0x214);
    c.F32("placeHeight", at + 0x218);
}

void VisitScoreboard(Codec& c, uint32_t at)
{
    VisitAvatarParams(c, at);
    c.Aid("lightTexture", at + 0x1C0);
}

void VisitSumoBlock(Codec& c, uint32_t at)
{
    VisitAvatarParams(c, at);
    c.Aid("impactCue", at + 0x1C0);
    c.F32("impactInterval", at + 0x1C4);
    c.F32("minImpulse", at + 0x1C8);
}

void VisitComponentCrate(Codec& c, uint32_t at)
{
    VisitAvatarParams(c, at);
    c.Aid("unk1C0", at + 0x1C0);
    c.Text("unlockFlagName", at + 0x1C4, 0x40);
    c.Aid("hologramTexture", at + 0x204);
}

// EntityPropsCPUFanUnitParams in game/props_cpu.h, which follows AvatarParams and not PropsParams.
void VisitFanUnit(Codec& c, uint32_t at)
{
    VisitAvatarParams(c, at);
    c.F32s("blowDirection", at + 0x1C0, 3);
    c.F32("windRadius", at + 0x1CC);
    c.F32("windLength", at + 0x1D0);
    c.U32("glowColour", at + 0x1D4);
    c.F32("coolTime", at + 0x1D8);
    c.F32("heatTime", at + 0x1DC);
    c.F32("bladeRunUpTime", at + 0x1E0);
    c.Aid("bladeAnimation", at + 0x1E4);
    c.F32("windStrength", at + 0x1E8);
    c.Text("indicatorName", at + 0x1EC, 0x40);
    c.U32("hotChallengeBits", at + 0x22C);
    c.U32("offChallengeBits", at + 0x230);
}

// BackgroundParams in game/background.h.
void VisitBackground(Codec& c, uint32_t at)
{
    VisitAvatarParams(c, at);
    c.Aid("modelList", at + 0x1C0);
    c.F32("boundsBelow", at + 0x1C4);
    c.F32("boundsAbove", at + 0x1C8);
    c.F32s("tint", at + 0x1CC, 3);
}

// RopeParams in game/rope.h.
void VisitRope(Codec& c, uint32_t at)
{
    VisitAvatarParams(c, at);
    c.Aid("segmentModelAsset", at + 0x1C0);
    c.Aid("unk1C4", at + 0x1C4);
    c.I32("usesOneModel", at + 0x1C8);
    c.F32("segmentMass", at + 0x1CC);
    c.F32("segmentLength", at + 0x1D0);
    c.F32("segmentRadius", at + 0x1D4);
    c.F32("angularDamping", at + 0x1D8);
    c.F32("linearDamping", at + 0x1DC);
    c.F32("inertiaScale", at + 0x1E0);
    c.F32("chainTau", at + 0x1E4);
    c.F32("chainDamping", at + 0x1E8);
    c.F32("chainMaxError", at + 0x1EC);
    c.I32("unk1F0", at + 0x1F0);
    c.I32("unk1F4", at + 0x1F4);
    c.I32("unk1F8", at + 0x1F8);
    c.F32("unk1FC", at + 0x1FC);
    c.Aid("rattleCue", at + 0x200);
    c.I32("limitsTurn", at + 0x204);
    c.I32("alternatesPlanes", at + 0x208);
    c.F32("coneLimit", at + 0x20C);
    c.F32("planeLimit", at + 0x210);
    c.F32("twistLimit", at + 0x214);
    c.F32("unk218", at + 0x218);
    c.Aid("magnetModelAsset", at + 0x21C);
    c.F32("magnetLength", at + 0x220);
    c.F32("magnetRadius", at + 0x224);
    c.F32("magnetMass", at + 0x228);
    c.F32("magnetPivotLength", at + 0x22C);
    c.Aid("ballModelAsset", at + 0x230);
    c.F32("ballLength", at + 0x234);
    c.F32("ballRadius", at + 0x238);
    c.F32("ballMass", at + 0x23C);
    c.F32("ballPivotLength", at + 0x240);
    c.Aid("stickCue", at + 0x244);
    c.Aid("letGoCue", at + 0x248);
    c.F32("phantomHalfSize", at + 0x24C);
    c.F32("pull", at + 0x250);
    c.Aid("wholeModelAsset", at + 0x254);
    c.I32("segmentCount", at + 0x258);
    c.F32("ropeLength", at + 0x25C);
    c.F32s("endPosition", at + 0x260, 3);
    c.I32("startKind", at + 0x26C);
    c.I32("endKind", at + 0x270);
    c.U32("startAttachBlock", at + 0x274);
    c.U32("endAttachBlock", at + 0x278);
    c.I32("limitsActiveCount", at + 0x27C);
    c.I32("activeCount", at + 0x280);
    c.I32("limitsLastActive", at + 0x284);
    c.I32("lastActive", at + 0x288);
}

// VehicleParams in game/vehicle_core.h.
void VisitVehicleParams(Codec& c, uint32_t at)
{
    VisitAvatarParams(c, at);
    c.I32("driver", at + 0x1C0);
    c.I32("secondRider", at + 0x1C4);
    c.I32("passenger", at + 0x1C8);
    c.U32("unk1CC", at + 0x1CC);
    c.Aid("blueprint", at + 0x1D0);
    c.Aid("gripFadeCue", at + 0x1D4);
    c.Aid("gripLostCue", at + 0x1D8);
}

// EntityAvatarJiggyFrameParams in game/avatar_jiggy_frame.h; the game never reads unk53C.
void VisitJiggyFrame(Codec& c, uint32_t at)
{
    VisitAvatarParams(c, at);
    c.Aids("partModels", at + 0x1C0, 12);
    c.I32("usesModelNodes", at + 0x1F0);
    c.F32s("placePositions", at + 0x1F4, 18);
    c.List("partFlagNames", at + 0x23C, 12, 0x40, VisitParamsName);
    c.U32("unk53C", at + 0x53C);
    c.F32s("unk540", at + 0x540, 3);
    c.F32("unk54C", at + 0x54C);
    c.F32("unk550", at + 0x550);
    c.F32("squareSpread", at + 0x554);
    c.F32("squareTime", at + 0x558);
    c.F32("unk55C", at + 0x55C);
    c.Aid("firstAppearCue", at + 0x560);
    c.Aid("secondAppearCue", at + 0x564);
    c.Aid("firstPlacedCue", at + 0x568);
    c.Aid("secondPlacedCue", at + 0x56C);
    c.Aid("animation", at + 0x570);
    c.Aid("animationEvents", at + 0x574);
}

constexpr ObjParamsClass kAvatarClasses[] = {
    {"objDefId_avatar", 0x1C0, VisitAvatarParams},
    {"objDefId_banjobg", 0x1D8, VisitBackground},
    {"objDefId_collectable", 0x21C, VisitCollectable},
    {"objDefId_entityAvatarAchievementUnlocker", 0x208, VisitAchievementUnlocker},
    {"objDefId_entityAvatarActorGenerator", 0x2FC, VisitActorGenerator},
    {"objDefId_entityAvatarAirGate", 0x1E8, VisitAirGate},
    {"objDefId_entityAvatarBall", 0x1FC, VisitBall},
    {"objDefId_entityAvatarBanjolandCactus", 0x1DC, VisitCactus},
    {"objDefId_entityAvatarBanjolandCactusPlatform", 0x1C0, VisitAvatarParams},
    {"objDefId_entityAvatarBanjolandLoggo", 0x210, VisitLoggo},
    {"objDefId_entityAvatarBanjolandTargetzan", 0x1E4, VisitTargetzan},
    {"objDefId_entityAvatarBlimp", 0x1D8, VisitBlimp},
    {"objDefId_entityAvatarBlocker", 0x200, VisitBlocker},
    {"objDefId_entityAvatarBoltHead", 0x210, VisitBoltHead},
    {"objDefId_entityAvatarBreakableMonitor", 0x1CC, VisitBreakableMonitor},
    {"objDefId_entityAvatarCPUBrightnessControlUnit", 0x1C8, VisitBrightnessControlUnit},
    {"objDefId_entityAvatarCPUBugZapper", 0x214, VisitBugZapper},
    {"objDefId_entityAvatarCPUConsoleAccessHatch", 0x1D0, VisitConsoleAccessHatch},
    {"objDefId_entityAvatarCPUFlubberFall", 0x1D8, VisitFlubberFall},
    {"objDefId_entityAvatarCPUFlubberSponge", 0x204, VisitFlubberSponge},
    {"objDefId_entityAvatarCPUFlubberSpongeSponge", 0x1C8, VisitFlubberSpongeSponge},
    {"objDefId_entityAvatarCPUFlubberUnit", 0x214, VisitFlubberUnit},
    {"objDefId_entityAvatarCPUGamePlayCreatorLocator", 0x1D4, VisitCreatorLocator},
    {"objDefId_entityAvatarCPULift", 0x1E4, VisitLift},
    {"objDefId_entityAvatarCPUSpinningDisk", 0x1E0, VisitSpinningDisk},
    {"objDefId_entityAvatarComponentCrate", 0x208, VisitComponentCrate},
    {"objDefId_entityAvatarContactDetector", 0x220, VisitContactDetector},
    {"objDefId_entityAvatarIncidentalSwarm", 0x1F4, VisitIncidentalSwarm},
    {"objDefId_entityAvatarJiggyFrame", 0x578, VisitJiggyFrame},
    {"objDefId_entityAvatarNuttyAcresBomb", 0x21C, VisitNuttyAcresBomb},
    {"objDefId_entityAvatarNuttyAcresCoconutCocoon", 0x328, VisitCoconutCocoon},
    {"objDefId_entityAvatarNuttyAcresFireball", 0x210, VisitFireball},
    {"objDefId_entityAvatarNuttyAcresMrPatch", 0x214, VisitMrPatch},
    {"objDefId_entityAvatarPitStop", 0x26C, VisitPitStop},
    {"objDefId_entityAvatarPortal", 0x288, VisitPortal},
    {"objDefId_entityAvatarProjectileCitrusSlick", 0x270, VisitProjectileCitrusSlick},
    {"objDefId_entityAvatarProjectileClockworkKazooie", 0x280, VisitProjectileClockworkKazooie},
    {"objDefId_entityAvatarProjectileEgg", 0x264, VisitProjectileEgg},
    {"objDefId_entityAvatarProjectileEmp", 0x268, VisitProjectileEmp},
    {"objDefId_entityAvatarProjectileFreezeezy", 0x26C, VisitProjectileFreezeezy},
    {"objDefId_entityAvatarProjectileGrenade", 0x264, VisitProjectileGrenade},
    {"objDefId_entityAvatarProjectileGruntbotSpawner", 0x288, VisitProjectileGruntbotSpawner},
    {"objDefId_entityAvatarProjectileLaser", 0x268, VisitProjectileLaser},
    {"objDefId_entityAvatarProjectileLiquidSquirter", 0x264, VisitProjectileEgg},
    {"objDefId_entityAvatarProjectileMumboBombo", 0x260, VisitProjectile},
    {"objDefId_entityAvatarProjectileRustbin", 0x2C4, VisitProjectileRustbin},
    {"objDefId_entityAvatarProjectileTorpedile", 0x26C, VisitProjectileTorpedile},
    {"objDefId_entityAvatarProjectileWeldarsBreath", 0x270, VisitProjectileWeldarsBreath},
    {"objDefId_entityAvatarShowDownTownCrane", 0x2A0, VisitCrane},
    {"objDefId_entityAvatarShowDownTownCraneSmall", 0x270, VisitCraneSmall},
    {"objDefId_entityAvatarShowDownTownGhostCharacter", 0x1D8, VisitGhostCharacter},
    {"objDefId_entityAvatarShowDownTownJigOVend", 0x348, VisitJigOVend},
    {"objDefId_entityAvatarShowDownTownJiggyBank", 0x418, VisitJiggyBank},
    {"objDefId_entityAvatarShowDownTownJiggyTamperer", 0x200, VisitFlagAvatar},
    {"objDefId_entityAvatarShowDownTownLOGsPalace", 0x340, VisitLOGsPalace},
    {"objDefId_entityAvatarShowDownTownLaserGate", 0x200, VisitFlagAvatar},
    {"objDefId_entityAvatarShowDownTownLockup", 0x204, VisitLockup},
    {"objDefId_entityAvatarShowDownTownPoliceSpawner", 0x304, VisitPoliceSpawner},
    {"objDefId_entityAvatarShowDownTownSafeHouse", 0x290, VisitSafeHouse},
    {"objDefId_entityAvatarShowDownTownWarpPad", 0x1DC, VisitWarpPad},
    {"objDefId_entityAvatarSimpleHits", 0x1C0, VisitAvatarParams},
    {"objDefId_entityAvatarSpecospy", 0x1D8, VisitSpecospy},
    {"objDefId_entityAvatarSphereDock", 0x258, VisitSphereDock},
    {"objDefId_entityAvatarSpiralMountainDumpster", 0x210, VisitDumpster},
    {"objDefId_entityAvatarTerroriumButton", 0x1D8, VisitButton},
    {"objDefId_entityAvatarTerroriumFloatberrySeed", 0x218, VisitFloatberrySeed},
    {"objDefId_entityAvatarTerroriumFlowerHead", 0x1C8, VisitFlowerHead},
    {"objDefId_entityAvatarTerroriumFungusBall", 0x1D8, VisitFungusBall},
    {"objDefId_entityAvatarTerroriumLiquidSquirter", 0x208, VisitLiquidSquirter},
    {"objDefId_entityAvatarTerroriumMudMonster", 0x204, VisitMudMonster},
    {"objDefId_entityAvatarTerroriumRotator", 0x1C4, VisitRotator},
    {"objDefId_entityAvatarTimedGate", 0x26C, VisitTimedGate},
    {"objDefId_entityAvatarWaterDetector", 0x1CC, VisitWaterDetector},
    {"objDefId_entityAvatarWeightSwitch", 0x234, VisitWeightSwitch},
    {"objDefId_entityAvatarWorldOfSportDartboardPlatform", 0x1E8, VisitDartboardPlatform},
    {"objDefId_entityAvatarWorldOfSportDomino", 0x1C0, VisitAvatarParams},
    {"objDefId_entityAvatarWorldOfSportHoop", 0x220, VisitHoop},
    {"objDefId_entityAvatarWorldOfSportHurdle", 0x1CC, VisitHurdle},
    {"objDefId_entityAvatarWorldOfSportPizzaStall", 0x214, VisitPizzaStall},
    {"objDefId_entityAvatarWorldOfSportRostrum", 0x21C, VisitRostrum},
    {"objDefId_entityAvatarWorldOfSportScoreboard", 0x1C4, VisitScoreboard},
    {"objDefId_entityAvatarWorldOfSportSumoBlock", 0x1CC, VisitSumoBlock},
    {"objDefId_entityPropsCPUFanUnit", 0x234, VisitFanUnit},
    {"objDefId_rope", 0x28C, VisitRope},
    {"objDefId_vehicle", 0x1DC, VisitVehicleParams},
};
} // namespace

void VisitAvatarParams(Codec& c, uint32_t at)
{
    c.F32s("position", at + 0x98, 3);
    c.F32s("anglesAndScale", at + 0xA4, 4);
    c.F32("modelScale", at + 0xB4);
    c.I32("modelVariant", at + 0xB8);
    c.I32("tintIndex", at + 0xBC);
    c.Aid("modelId", at + 0xC0);
    c.Aid("havokId", at + 0xC4);
    c.Aid("animationId", at + 0xC8);
    c.Aid("animationEventsId", at + 0xCC);
    c.Aid("animSetId", at + 0xD0);
    c.Aid("calloutsId", at + 0xD4);
    c.Aid("ragdollId", at + 0xD8);
    c.U32("attachedFxId", at + 0xDC);
    c.U16("attachedFxBone", at + 0xE0);
    c.U16("elementId", at + 0xE4);
    c.U16("linkedElementId", at + 0xE6);
    c.I32("unkE8", at + 0xE8);
    c.U8("skipsScriptHandle", at + 0xEE);
    c.U32("gameRef", at + 0xF0);
    c.U32("staysAfterGame", at + 0xF4);
    c.U32("scoreContribution", at + 0xF8);
    c.U32("takesBodyFromAsset", at + 0xFC);
    c.F32("restitution", at + 0x100);
    c.F32("friction", at + 0x104);
    c.F32("mass", at + 0x108);
    c.U32("bodyStartsActive", at + 0x10C);
    c.F32s("centerOfMassOffset", at + 0x110, 3);
    c.U32("hasCollisionSound", at + 0x11C);
    c.Text("collisionSoundName", at + 0x120, 0x40);
    c.U32("makesProbe", at + 0x160);
    c.U32("isBuoyant", at + 0x164);
    c.U32("probeDragLevel", at + 0x168);
    c.Aid("probeId", at + 0x16C);
    c.Text("collisionEffectName", at + 0x170, 0x40);
    c.F32("collisionDamageScale", at + 0x1B0);
    c.U32("navigationKind", at + 0x1B4);
    c.U32("usableOnline", at + 0x1B8);
    c.U32("ownerOnlyOnline", at + 0x1BC);
}

std::span<const ObjParamsClass> AvatarParamsClasses()
{
    return kAvatarClasses;
}
} // namespace assets
