#include "assets/record_types.h"

// Challenge assets: ChallengeGameRecord records in game/worlds.h, chained by size. Type 1 is that struct, 2 the
// LinkRecord of game/mp_level_game.cpp, and 4 and up what its setup FnTable82100A40_<type - 4> in mp_objectives.cpp reads.
namespace assets
{
namespace
{
constexpr uint32_t kEnd = 0;
constexpr uint32_t kStart = 1;
constexpr uint32_t kLink = 2;
constexpr uint32_t kNameBytes = 0x40;

void VisitStart(Codec& c, uint32_t at)
{
    c.Text("worldNameKey", at + 0x10, 0x20);
    c.Text("nameKey", at + 0x30, 0x20);
    c.Text("styleKey", at + 0x50, 0x20);
    c.U32("gameRef", at + 0x70);
    c.U32("resetGroups", at + 0x74);
    c.Aid("vehicleId", at + 0x78);
    c.U32("playerCount", at + 0x7C);
    c.I32("seatsPlayerInVehicle", at + 0x80);
    c.I32("playerElementId", at + 0x84);
    c.I32("usesPlayersVehicle", at + 0x88);
    c.I32("holdsGroupsAtCountdown", at + 0x8C);
    c.I32("endlessResources", at + 0x90);
    c.I32("wheelsNotDriven", at + 0x94);
    c.F32("finishLimit", at + 0x98);
    c.I32("usesCustomFinishLimit", at + 0x9C);
    c.Aid("blockLimitsId", at + 0xA0);
    c.Aid("objectParamsId", at + 0xA4);
    c.U32("secondObjectParamsId", at + 0xA8);
    c.I32("gruntbotSetup", at + 0xAC);
    c.Aid("soundTableId", at + 0xB4);
    c.F32("unkB8", at + 0xB8);
    c.Aid("startDialogId", at + 0xBC);
    c.Aid("wonStartDialogId", at + 0xC0);
    c.Aid("objectivesDialogId", at + 0xC4);
    c.Aid("passDialogId", at + 0xC8);
    c.Aid("failDialogId", at + 0xCC);
    c.Aid("introDialogId", at + 0xD0);
    c.Aid("endDialogId", at + 0xD4);
    c.Text("skipIntroFlagName", at + 0xD8, kNameBytes);
    c.Text("unk118", at + 0x118, kNameBytes);
    c.Text("notesFlagName", at + 0x158, kNameBytes);
    c.Text("jiggyFlagName", at + 0x198, kNameBytes);
    c.Text("trophyFlagName", at + 0x1D8, kNameBytes);
    c.Text("winCounterName", at + 0x218, kNameBytes);
    c.I32("jiggyCount", at + 0x258);
    c.Text("bestResultCounterName", at + 0x25C, kNameBytes);
    c.U32("finishedFlag", at + 0x29C);
    c.I32("awardsBingoCard", at + 0x2A0);
    c.I32("hidesBestScore", at + 0x2A4);
    c.I32("rankMode", at + 0x2A8);
    c.I32("lowerIsBetter", at + 0x2AC);
    c.U32("sideScoreRule", at + 0x2B0);
    c.U32("sidePlaceRule", at + 0x2B4);
    c.I32("unk2B8", at + 0x2B8);
    c.I32("unk2BC", at + 0x2BC);
    c.I32("unk2C0", at + 0x2C0);
    c.Aid("unk2C4", at + 0x2C4);
    c.F32s("medalMarks", at + 0x2C8, 4);
    c.I32("isTimeLimited", at + 0x2D8);
    c.I32("unk2DC", at + 0x2DC);
    c.I32("hasNoMedals", at + 0x2E0);
    c.I32("passScore", at + 0x2E4);
    c.I32("unk2E8", at + 0x2E8);
    c.F32("timeLimit", at + 0x2EC);
    c.I32("targetScoreRule", at + 0x2F0);
    c.I32("targetScore", at + 0x2F4);
    c.I32("timeUpRule", at + 0x2F8);
    c.I32("challengeId", at + 0x2FC);
    c.I32("hasRounds", at + 0x300);
    c.I32("roundCount", at + 0x304);
    c.Aid("movieId", at + 0x308);
    c.Text("objectTypeName", at + 0x30C, kNameBytes);
    c.Text("indicatorTypeName", at + 0x34C, kNameBytes);
    c.Text("secondObjectTypeName", at + 0x38C, kNameBytes);
    c.Text("secondIndicatorTypeName", at + 0x3CC, kNameBytes);
    c.Text("removedObjectTypeNames0", at + 0x40C, kNameBytes);
    c.Text("removedObjectTypeNames1", at + 0x44C, kNameBytes);
    c.Text("removedObjectTypeNames2", at + 0x48C, kNameBytes);
    c.Text("removedObjectTypeNames3", at + 0x4CC, kNameBytes);
    c.Text("removedObjectTypeNames4", at + 0x50C, kNameBytes);
    c.Text("removedObjectTypeNames5", at + 0x54C, kNameBytes);
    c.Text("removedObjectTypeNames6", at + 0x58C, kNameBytes);
    c.Text("removedObjectTypeNames7", at + 0x5CC, kNameBytes);
}

void VisitLink(Codec& c, uint32_t at)
{
    c.I32("resultRule", at + 0x10);
    c.I32("group", at + 0x14);
    c.F32("timeLimit", at + 0x18);
    c.I32("passesUndecided", at + 0x1C);
    c.I32("passGroup", at + 0x20);
    c.I32("failGroup", at + 0x24);
    c.I32("moodResult", at + 0x28);
    c.I32("showsCountdown", at + 0x2C);
}

void Visit4(Codec& c, uint32_t at)
{
    c.I32("targetCount", at + 0x10);
    c.I32("region", at + 0x14);
    c.I32("marksRegion", at + 0x18);
    c.I32("scorePerObject", at + 0x1C);
    c.Text("objectIndicator", at + 0x20, kNameBytes);
    c.Text("regionIndicator", at + 0x60, kNameBytes);
}

void Visit5(Codec& c, uint32_t at)
{
    c.F32("margin", at + 0x10);
    c.I32("testsPreviousPoint", at + 0x14);
    c.I32("scorePerPoint", at + 0x18);
    c.I32("pointGroup", at + 0x1C);
    c.Text("pointIndicator", at + 0x20, kNameBytes);
    c.I32("hidesUntilStart", at + 0x60);
    c.I32("hidesAllPoints", at + 0x64);
    c.F32("timeAfterDone", at + 0x68);
    c.I32("laps", at + 0x6C);
    c.I32("resetsPoints", at + 0x70);
    c.I32("usesSpeedGates", at + 0x74);
    c.Text("objectIndicator", at + 0x78, kNameBytes);
}

void Visit6(Codec& c, uint32_t at)
{
    c.I32("region", at + 0x10);
    c.I32("marksRegion", at + 0x14);
    c.Aid("blueprint", at + 0x18);
    c.I32("points", at + 0x1C);
    c.Text("blockIndicator", at + 0x20, kNameBytes);
}

void Visit7(Codec& c, uint32_t at)
{
    c.F32("targetScore", at + 0x10);
    c.I32("region", at + 0x14);
    c.I32("locksInput", at + 0x18);
    c.I32("unk1C", at + 0x1C);
    c.I32("pointGroup", at + 0x20);
    c.Text("gateIndicator", at + 0x24, kNameBytes);
    c.I32("keepsGateShown", at + 0x64);
    c.I32("scoreRegion", at + 0x68);
    c.I32("marksRegion", at + 0x6C);
    c.I32("texturesScoreRegions", at + 0x70);
    c.F32("slowTimeLimit", at + 0x74);
    c.F32("fastSpeed", at + 0x78);
    c.F32("fastSpeedAcross", at + 0x7C);
    c.I32("needsRide", at + 0x80);
    c.F32("scoreWait", at + 0x84);
    c.I32("showsHolograms", at + 0x88);
}

void Visit8(Codec& c, uint32_t at)
{
    c.I32("countsInside", at + 0x10);
    c.I32("region", at + 0x14);
    c.I32("marksRegion", at + 0x18);
    c.I32("targetCount", at + 0x1C);
    c.I32("failCount", at + 0x20);
    c.I32("pointsEach", at + 0x24);
    c.I32("needsSlow", at + 0x28);
    c.F32("slowSpeed", at + 0x2C);
    c.I32("countsOnce", at + 0x30);
    c.I32("objectsVanish", at + 0x34);
    c.I32("glowsWhenCounted", at + 0x38);
    c.U32("glowColour", at + 0x3C);
    c.Text("objectIndicator", at + 0x40, kNameBytes);
    c.Text("unk80", at + 0x80, kNameBytes);
    c.Text("regionIndicator", at + 0xC0, kNameBytes);
    c.Text("countedEffect", at + 0x100, 0x20);
    c.F32("dialogDistance", at + 0x120);
    c.Aid("dialog", at + 0x124);
    c.I32("side", at + 0x128);
    c.Aid("avatar", at + 0x12C);
    c.I32("tintsAvatar", at + 0x130);
    c.I32("tintsObjects", at + 0x134);
    c.I32("sideOnly", at + 0x138);
    c.I32("creatorOnly", at + 0x13C);
    c.I32("usesSideState", at + 0x140);
    c.I32("objectsReturn", at + 0x144);
}

void Visit10(Codec& c, uint32_t at)
{
    c.I32("pointsEach", at + 0x10);
    c.I32("targetCount", at + 0x14);
    c.Text("objectIndicator", at + 0x18, kNameBytes);
    c.I32("showsPoints", at + 0x58);
}

void Visit11(Codec& c, uint32_t at)
{
    c.F32("targetHeight", at + 0x10);
    c.Text("objectIndicator", at + 0x14, kNameBytes);
}

void Visit12(Codec& c, uint32_t at)
{
    c.Aid("blockAsset", at + 0x10);
    c.I32("vehicleAsset", at + 0x14);
    c.I32("unk18", at + 0x18);
    c.I32("pointsEach", at + 0x1C);
    c.Text("blockIndicator", at + 0x20, kNameBytes);
}

void Visit13(Codec& c, uint32_t at)
{
    c.I32("targetCount", at + 0x10);
    c.I32("countsStateZero", at + 0x14);
    c.I32("pointsEach", at + 0x18);
    c.Text("objectIndicator", at + 0x1C, kNameBytes);
    c.I32("passesWhenDone", at + 0x5C);
    c.I32("keepsObjects", at + 0x60);
}

void Visit14(Codec& c, uint32_t at)
{
    c.Aid("blockAsset", at + 0x10);
    c.I32("targetCount", at + 0x14);
    c.I32("pointsPerBlock", at + 0x18);
}

void Visit15(Codec& c, uint32_t at)
{
    c.F32("downHealth", at + 0x10);
    c.I32("passesWhenDone", at + 0x14);
    c.Text("objectIndicator", at + 0x18, kNameBytes);
    c.Aid("badgeTexture", at + 0x58);
    c.Aid("unk5C", at + 0x5C);
}

void Visit16(Codec& c, uint32_t at)
{
    c.I32("passesWhenDone", at + 0x10);
    c.I32("endsAtOnce", at + 0x14);
    c.I32("needsFast", at + 0x18);
    c.F32("speedLimit", at + 0x1C);
}

void Visit19(Codec& c, uint32_t at)
{
    c.F32("delay", at + 0x10);
    c.Aid("dialog", at + 0x14);
    c.I32("endResult", at + 0x18);
}

void Visit23(Codec& c, uint32_t at)
{
    c.F32("targetTime", at + 0x10);
    c.F32("targetDistance", at + 0x14);
    c.I32("passesWhenDone", at + 0x18);
}

void Visit24(Codec& c, uint32_t at)
{
    c.Text("objectTypeName", at + 0x10, kNameBytes);
    c.Text("objectIndicator", at + 0x50, kNameBytes);
}

void Visit25(Codec& c, uint32_t at)
{
    c.U32("elementGroups", at + 0x10);
    c.I32("resetsGroups", at + 0x14);
    c.Aid("dialog", at + 0x18);
}

void Visit26(Codec& c, uint32_t at)
{
    c.F32("targetTotal", at + 0x10);
    c.I32("region", at + 0x14);
    c.I32("marksRegion", at + 0x18);
    c.Text("regionIndicator", at + 0x1C, kNameBytes);
}

void Visit28(Codec& c, uint32_t at)
{
    c.I32("region", at + 0x10);
    c.Aid("avatar", at + 0x14);
    c.I32("avatarRaise", at + 0x18);
    c.I32("element", at + 0x1C);
    c.I32("isPathLooped", at + 0x20);
    c.I32s("tickScores", at + 0x24, 8);
    c.I32("tickSeconds", at + 0x44);
    c.I32("showsEffect", at + 0x48);
    c.I32("targetScore", at + 0x4C);
    c.Text("regionIndicator", at + 0x50, kNameBytes);
    c.I32("hasDigitModels", at + 0x90);
    c.Aids("digitModels", at + 0x94, 10);
    c.F32("digitHeight", at + 0xBC);
    c.F32("digitScale", at + 0xC0);
    c.F32("digitSpacing", at + 0xC4);
}

void Visit30(Codec& c, uint32_t at)
{
    c.I32("unk10", at + 0x10);
    c.I32("countLimit", at + 0x14);
    c.I32("isPass", at + 0x18);
    c.I32("pointsPerCount", at + 0x1C);
    c.I32("onlyForcedInWait", at + 0x20);
    c.F32("waitAfterCount", at + 0x24);
    c.F32("targetStopSpeed", at + 0x28);
}

void Visit32(Codec& c, uint32_t at)
{
    c.I32("region", at + 0x10);
    c.Aid("avatar", at + 0x14);
    c.I32("outsideDamage", at + 0x18);
    c.I32("damageInterval", at + 0x1C);
    c.I32("startLives", at + 0x20);
    c.I32("addsLives", at + 0x24);
    c.I32("livesStep", at + 0x28);
    c.I32("countsLives", at + 0x2C);
    c.I32("failsWithoutLives", at + 0x30);
    c.I32("wrecksDestroyed", at + 0x34);
}

void Visit34(Codec& c, uint32_t at)
{
    c.I32("targetCount", at + 0x10);
    c.I32("pointsEach", at + 0x14);
    c.F32("waitAfterFall", at + 0x18);
    c.I32("holdsPlayer", at + 0x1C);
}

void Visit38(Codec& c, uint32_t at)
{
    c.I32("skipsDialogs", at + 0x10);
    c.F32("holdTime", at + 0x14);
    c.I32("freezesWorld", at + 0x18);
}

void Visit41(Codec& c, uint32_t at)
{
    c.I32("unk10", at + 0x10);
    c.Text("objectIndicator", at + 0x14, kNameBytes);
}

void Visit43(Codec& c, uint32_t at)
{
    c.Aid("viewportAsset", at + 0x10);
    c.I32("timePerCount", at + 0x14);
}

// The types that are only words, up to their size.
void VisitWords(Codec& c, uint32_t at, uint32_t size)
{
    c.I32("unk10", at + 0x10);
    if (size > 0x14)
        c.I32("unk14", at + 0x14);
    if (size > 0x18)
        c.I32("unk18", at + 0x18);
    if (size > 0x1C)
        c.I32("unk1C", at + 0x1C);
}

void VisitObjective(Codec& c, uint32_t at, uint32_t type, uint32_t size)
{
    if (type == 4)
        Visit4(c, at);
    else if (type == 5)
        Visit5(c, at);
    else if (type == 6)
        Visit6(c, at);
    else if (type == 7)
        Visit7(c, at);
    else if (type == 8)
        Visit8(c, at);
    else if (type == 10)
        Visit10(c, at);
    else if (type == 11)
        Visit11(c, at);
    else if (type == 12)
        Visit12(c, at);
    else if (type == 13)
        Visit13(c, at);
    else if (type == 14)
        Visit14(c, at);
    else if (type == 15)
        Visit15(c, at);
    else if (type == 16)
        Visit16(c, at);
    else if (type == 19)
        Visit19(c, at);
    else if (type == 23)
        Visit23(c, at);
    else if (type == 24)
        Visit24(c, at);
    else if (type == 25)
        Visit25(c, at);
    else if (type == 26)
        Visit26(c, at);
    else if (type == 28)
        Visit28(c, at);
    else if (type == 30)
        Visit30(c, at);
    else if (type == 32)
        Visit32(c, at);
    else if (type == 33 || type == 40)
        c.F32("unk10", at + 0x10);
    else if (type == 34)
        Visit34(c, at);
    else if (type == 38)
        Visit38(c, at);
    else if (type == 41)
        Visit41(c, at);
    else if (type == 43)
        Visit43(c, at);
    else if (type == 9 || type == 17 || type == 20 || type == 27 || type == 29 || type == 31 || type == 35 ||
             type == 37 || type == 39 || type == 44)
        VisitWords(c, at, size);
    else if (type != 36)
        c.Fail("a challenge record of an unknown type");
}
} // namespace

void VisitChallenge(Codec& c, uint32_t at)
{
    c.BeginList("records");
    while (c.Ok() && at < c.Size())
    {
        c.BeginItem();
        const uint32_t type = c.U32("type", at);
        c.I32("combineMode", at + 0x04);
        c.I32("groupId", at + 0x08);
        const uint32_t size = c.U32("size", at + 0x0C);
        if (type == kStart)
            VisitStart(c, at);
        else if (type == kLink)
            VisitLink(c, at);
        else if (type != kEnd)
            VisitObjective(c, at, type, size);
        c.EndItem();
        if (size == 0)
            c.Fail("a challenge record without a size");
        at += size;
    }
    c.EndList();
}
} // namespace assets
