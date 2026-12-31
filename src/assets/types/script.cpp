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

bool HasNameAndWord(uint32_t type)
{
    return type == 34 || type == 72 || type == 93 || type == 103 || type == 109 || type == 137 || type == 139 ||
           type == 144 || type == 163;
}

// Command 1.
void VisitBackgroundCommand(Codec& c, uint32_t at)
{
    c.Aid("modelId", at + 0x08);
    c.Aid("mapTexture", at + 0x0C);
    c.Aid("navigationMeshAsset", at + 0x10);
    c.Aid("preprocessedMeshAsset", at + 0x14);
    c.Aid("shapesAsset", at + 0x18);
    c.F32s("unk1C", at + 0x1C, 2);
    c.F32("wantedCellSizeX", at + 0x24);
    c.F32("wantedCellSizeY", at + 0x28);
    c.F32("wantedCellSizeZ", at + 0x2C);
    c.F32s("unk30", at + 0x30, 3);
}

// Command 16.
void VisitCutsceneCommand(Codec& c, uint32_t at)
{
    c.Aid("cutscene", at + 0x08);
    c.U8("endsInTransition", at + 0x0C);
    c.U8("waitsUntilDone", at + 0x0F);
    c.U32("holdsOnlyGroup1", at + 0x10);
    c.I32("canSkip", at + 0x14);
    c.F32("continueBeforeEnd", at + 0x18);
}

// Command 18.
void VisitMovieCommand(Codec& c, uint32_t at)
{
    c.Aid("movie", at + 0x08);
    c.F32("decibels", at + 0x0C);
    c.I32("unk10", at + 0x10);
    c.I32("introKind", at + 0x14);
    c.F32("fadeInTime", at + 0x18);
    c.F32("fadeOutTime", at + 0x1C);
}

// Command 25.
void VisitMusicCommand(Codec& c, uint32_t at)
{
    c.U32("cue", at + 0x08);
    c.F32("volume", at + 0x0C);
    c.U8("playsDirectly", at + 0x12);
    c.U8("ducksBackground", at + 0x13);
}

// Command 39.
void VisitLightingCommand(Codec& c, uint32_t at)
{
    c.U32("ambientColor", at + 0x08);
    c.U32("lightColor", at + 0x0C);
    c.F32("lightPitch", at + 0x10);
    c.F32("lightYaw", at + 0x14);
    c.F32("lightIntensity", at + 0x1C);
    c.U32("alternateAmbientColor", at + 0x20);
}

// Command 44.
void VisitSkyModelCommand(Codec& c, uint32_t at)
{
    c.Aid("model", at + 0x08);
    c.U32("staysAtOrigin", at + 0x0C);
    c.F32s("spinRates", at + 0x10, 3);
    c.U32("marksStencil", at + 0x1C);
}

// Command 83.
void VisitFogCommand(Codec& c, uint32_t at)
{
    c.U32("unk08", at + 0x08);
    c.F32("fogStart", at + 0x0C);
    c.F32("fogEnd", at + 0x10);
    c.F32("fogAmount", at + 0x14);
    c.F32("desaturation", at + 0x18);
    c.F32("desaturateStart", at + 0x1C);
    c.F32("desaturateEnd", at + 0x20);
    c.U32("fogColor", at + 0x24);
    c.F32("fogBlendTime", at + 0x28);
    c.F32("fogBlendBackTime", at + 0x2C);
    c.F32s("waterFogValues", at + 0x30, 4);
    c.U32("waterFogColor", at + 0x40);
    c.U32("waterEffectColor", at + 0x44);
    c.F32("waterEffectColorScale", at + 0x48);
}

// Command 105.
void VisitCloudsCommand(Codec& c, uint32_t at)
{
    c.I32("cloudCount", at + 0x08);
    c.U8s("color", at + 0x0C, 4);
    c.Aid("texture", at + 0x10);
    c.Aid("secondTexture", at + 0x14);
    c.U32("hasShadow", at + 0x18);
    c.Aid("shadowTexture", at + 0x1C);
    c.F32s("cloudValues", at + 0x20, 18);
    c.U32("hasFlatClouds", at + 0x68);
    c.U32("flatCloudCount", at + 0x6C);
    c.Aid("flatCloudShadowTexture", at + 0x70);
    c.F32s("flatCloudValues", at + 0x74, 11);
}

// Command 111.
void VisitNpcChallengeCommand(Codec& c, uint32_t at)
{
    c.Text("npcTypeName", at + 0x08, kNameBytes);
    c.Text("challengeFlagName", at + 0x48, kNameBytes);
    c.Aid("challengeId", at + 0x88);
    c.Aid("goalsId", at + 0x8C);
    c.Aid("runningGoalsId", at + 0x90);
    c.Aid("doneGoalsId", at + 0x94);
}

// Command 114.
void VisitPollenCommand(Codec& c, uint32_t at)
{
    c.Aid("texture", at + 0x08);
    c.I32("particleCount", at + 0x0C);
    c.F32("boxHalfSize", at + 0x10);
    c.F32("pointSize", at + 0x14);
    c.F32("opacity", at + 0x18);
    c.F32("driftSpeed", at + 0x1C);
    c.I32("blendMode", at + 0x20);
}

// Command 115.
void VisitButterfliesCommand(Codec& c, uint32_t at)
{
    c.Aid("texture", at + 0x08);
    c.I32("count", at + 0x0C);
    c.F32("butterflySize", at + 0x10);
    c.F32("minWait", at + 0x14);
    c.F32("maxWait", at + 0x18);
}

// Command 122.
void VisitWindSpritesCommand(Codec& c, uint32_t at)
{
    c.Aid("texture", at + 0x08);
    c.Aid("secondTexture", at + 0x0C);
    c.U32("count", at + 0x10);
    c.F32("minSize", at + 0x14);
    c.F32("maxSize", at + 0x18);
}

// Command 125, copied as it is over LevelWaterSheet's swellScale to waterKind, in game/entity_math.h.
void VisitWaterSheetCommand(Codec& c, uint32_t at)
{
    c.F32("swellScale", at + 0x08);
    c.F32("farWaveScale", at + 0x0C);
    c.F32("swellHeight", at + 0x10);
    c.F32("rippleHeight", at + 0x14);
    c.F32("rippleSpeed", at + 0x18);
    c.F32("sheetShorePerDepth", at + 0x1C);
    c.F32("gridShorePerDepth", at + 0x20);
    c.F32("swellSpeed", at + 0x24);
    c.F32("farWaveSpeed", at + 0x28);
    c.F32("swellOffset", at + 0x2C);
    c.F32("farWaveOffset", at + 0x30);
    c.F32("piecesPerLength", at + 0x34);
    c.F32("highlightSharpness", at + 0x38);
    c.U8s("highlightColour", at + 0x3C, 4);
    c.F32("secondHighlightSharpness", at + 0x40);
    c.U8s("secondHighlightColour", at + 0x44, 4);
    c.F32("murk", at + 0x48);
    c.F32("distortion", at + 0x4C);
    c.F32("leastReflection", at + 0x50);
    c.F32("mostReflection", at + 0x54);
    c.F32("reflectionStrength", at + 0x58);
    c.F32("highlightOpacity", at + 0x5C);
    c.F32("foamStrength", at + 0x60);
    c.F32("sunShare", at + 0x64);
    c.F32("swellPhaseSpread", at + 0x68);
    c.F32("foamScale", at + 0x6C);
    c.F32("foamSpeed", at + 0x70);
    c.F32("blurByDistance", at + 0x74);
    c.U8s("shoreColour", at + 0x78, 4);
    c.F32("shoreHeightOffset", at + 0x7C);
    c.F32("skyStrength", at + 0x80);
    c.F32("unk84", at + 0x84);
    c.F32("leastBehind", at + 0x88);
    c.F32("pullStrength", at + 0x8C);
    c.F32("greatestPullDistance", at + 0x90);
    c.F32("pullExponent", at + 0x94);
    c.F32("eyeSnapX", at + 0x98);
    c.F32("eyeSnapZ", at + 0x9C);
    c.F32("screenMargin", at + 0xA0);
    c.U8s("swellColour", at + 0xA4, 4);
    c.U8s("waterColour", at + 0xA8, 4);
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
    c.I32("hasNoHoles", at + 0x11C);
    c.U32("waterKind", at + 0x120);
}

// Command 126.
void VisitSecondLightCommand(Codec& c, uint32_t at)
{
    c.I32("unk08", at + 0x08);
    c.U32("secondLightColor", at + 0x0C);
    c.F32("lightPitch", at + 0x10);
    c.F32("lightYaw", at + 0x14);
    c.F32("secondLightIntensity", at + 0x1C);
}

// Command 127.
void VisitTurningPartCommand(Codec& c, uint32_t at)
{
    c.Aid("model", at + 0x08);
    c.F32("turnRate", at + 0x0C);
    c.U32("bone", at + 0x10);
    c.U32("axis", at + 0x14);
}

void VisitZonePair(Codec& c, uint32_t at)
{
    c.U32("zoneId", at);
    c.U32("cue", at + 0x04);
}

// Command 133.
void VisitZoneCuesCommand(Codec& c, uint32_t at)
{
    c.U32("zoneSource", at + 0x08);
    c.List("zoneCues", at + 0x0C, kZonePairs, 8, VisitZonePair);
}

// Command 135.
void VisitShadowRangesCommand(Codec& c, uint32_t at)
{
    c.U32("drawsFarShadowTile", at + 0x08);
    c.F32("shadowDistance", at + 0x0C);
    c.F32("secondShadowDistance", at + 0x10);
    c.F32("shadowScale", at + 0x14);
    c.F32("secondShadowScale", at + 0x18);
    c.F32("unk1C", at + 0x1C);
    c.F32("unk20", at + 0x20);
    c.F32("unk24", at + 0x24);
}

// Command 150.
void VisitWaterLevelCommand(Codec& c, uint32_t at)
{
    c.U32("setsSheet", at + 0x08);
    c.U32("body", at + 0x0C);
    c.U32("movesLayer", at + 0x10);
    c.U32("disablesLayer", at + 0x14);
    c.F32("targetHeight", at + 0x18);
    c.F32("speed", at + 0x1C);
    c.U32("setsHeightAtOnce", at + 0x20);
}

// Command 160: five colours, a byte a channel.
void VisitWaterColoursCommand(Codec& c, uint32_t at)
{
    c.U8s("highlightColour", at + 0x08, 4);
    c.U8s("secondHighlightColour", at + 0x0C, 4);
    c.U8s("shoreColour", at + 0x10, 4);
    c.U8s("swellColour", at + 0x14, 4);
    c.U8s("waterColour", at + 0x18, 4);
}

// Command 167.
void VisitRandomMovieCommand(Codec& c, uint32_t at)
{
    c.Aids("movies", at + 0x08, 6);
    c.F32("decibels", at + 0x20);
    c.I32("unk24", at + 0x24);
    c.I32("introKind", at + 0x28);
    c.F32("fadeInTime", at + 0x2C);
    c.F32("fadeOutTime", at + 0x30);
}

// The commands whose args start with a char array.
bool VisitNamed(Codec& c, uint32_t at, uint32_t type)
{
    if (HasNameAndWord(type))
    {
        c.Text("name", at + 0x08, kNameBytes);
        if (type == 34)
            c.U32("shapeElementId", at + 0x48);
        else if (type == 109 || type == 139)
            c.U32("elementId", at + 0x48);
        else if (type == 144)
            c.U32("leastCount", at + 0x48);
        else if (type == 163)
            c.U32("shows", at + 0x48);
        else
            c.U32("flagValue", at + 0x48);
    }
    else if (type == 50 || type == 156)
        c.Text("name", at + 0x08, kNameBytes);
    else if (type == 80)
        c.Text("unk08", at + 0x08, kLongNameBytes);
    else if (type == 87)
    {
        c.Text("objectTypeName", at + 0x08, kNameBytes);
        c.Aid("goalsId", at + 0x48);
        c.U32("repeatsGoals", at + 0x4C);
    }
    else if (type == 88)
    {
        c.Text("objectTypeName", at + 0x08, kNameBytes);
        c.U32("isRemovedOnceMet", at + 0x4C);
        c.F32("delay", at + 0x50);
    }
    else if (type == 96)
    {
        c.Text("unk08", at + 0x08, kNameBytes);
        c.Aid("gameId", at + 0x48);
        c.I32("showsStartDisplay", at + 0x4C);
    }
    else if (type == 111)
        VisitNpcChallengeCommand(c, at);
    else if (type == 136)
    {
        c.Text("attachmentName", at + 0x08, kLongNameBytes);
        c.U32("isHidden", at + 0x108);
    }
    else if (type == 152)
    {
        c.Text("constraintName", at + 0x08, kNameBytes);
        c.F32("speed", at + 0x48);
        c.F32("motorForce", at + 0x4C);
    }
    else if (type == 159)
    {
        c.Text("attachmentName", at + 0x08, kLongNameBytes);
        c.U32("modelValueIndex", at + 0x108);
        c.U32("modelValue", at + 0x10C);
    }
    else if (type == 161)
    {
        c.Text("variableName", at + 0x08, 0x20);
        c.F32("value", at + 0x28);
    }
    else
        return false;
    return true;
}

// The commands of one word. The game does nothing for command 5.
bool VisitOneWord(Codec& c, uint32_t at, uint32_t type)
{
    if (type == 4)
        c.U32("flags", at + 0x08);
    else if (type == 5)
        c.U32("unk08", at + 0x08);
    else if (type == 15)
        c.U32("releases", at + 0x08);
    else if (type == 35)
        c.U32("shapeId", at + 0x08);
    else if (type == 60)
        c.U32("elementId", at + 0x08);
    else if (type == 89)
        c.F32("delay", at + 0x08);
    else if (type == 99)
        c.U32("gameResult", at + 0x08);
    else if (type == 100)
        c.U32("dialogAnswer", at + 0x08);
    else if (type == 101 || type == 102)
        c.U32("elementGroups", at + 0x08);
    else if (type == 118)
        c.U32("count", at + 0x08);
    else if (type == 120)
        c.U32("viewportIndex", at + 0x08);
    else if (type == 129)
        c.I32("infoPointId", at + 0x08);
    else if (type == 130)
        c.I32("levelNumber", at + 0x08);
    else if (type == 138)
        c.U32("display", at + 0x08);
    else if (type == 140)
        c.U32("vehicleElementId", at + 0x08);
    else if (type == 148)
        c.U32("scatterVariant", at + 0x08);
    else if (type == 149)
        c.F32("chance", at + 0x08);
    else if (type == 151)
        c.I32("notes", at + 0x08);
    else if (type == 158)
        c.U32("blobColour", at + 0x08);
    else if (type == 164)
        c.U32("shows", at + 0x08);
    else
        return false;
    return true;
}

// The commands of a few words.
bool VisitShort(Codec& c, uint32_t at, uint32_t type)
{
    if (HasOneAid(type))
        c.Aid("asset", at + 0x08);
    else if (type == 3)
    {
        c.Aid("bundle", at + 0x0C);
        c.Aid("streamBundle", at + 0x10);
    }
    else if (type == 28)
    {
        c.I32("time", at + 0x08);
        c.U32("ignoresHolds", at + 0x0C);
    }
    else if (type == 45)
    {
        c.U32("cue", at + 0x08);
        c.F32("volume", at + 0x0C);
    }
    else if (type == 52)
        c.U32("userDistance", at + 0x0C);
    else if (type == 78)
    {
        c.Aid("elementsId", at + 0x08);
        c.Aid("highElementsId", at + 0x0C);
    }
    else if (type == 84)
        c.F32s("rangesAndFade", at + 0x08, 7);
    else if (type == 90)
    {
        c.Aid("asset", at + 0x08);
        c.I32("popsWhenDone", at + 0x0C);
    }
    else if (type == 123)
    {
        c.Aid("asset", at + 0x08);
        c.I32("sceneId", at + 0x0C);
    }
    else if (type == 108)
        c.F32s("bloomValues", at + 0x08, 5);
    else if (type == 117)
    {
        c.U32("shapeId", at + 0x08);
        c.Text("objectTypeName", at + 0x0C, kNameBytes);
    }
    else if (type == 121)
    {
        c.Aid("windTexture", at + 0x08);
        c.F32s("cornersAndGusts", at + 0x0C, 9);
    }
    else if (type == 128)
        c.Aids("sharedEnvMapFaceIds", at + 0x08, 6);
    else if (type == 132)
    {
        c.U32("megabytes", at + 0x08);
        c.U32("blockCount", at + 0x0C);
    }
    else if (type == 141)
    {
        c.U32("elementId", at + 0x08);
        c.U32("seatsPlayer", at + 0x0C);
    }
    else if (type == 146)
    {
        c.Aid("reverbLevelsId", at + 0x08);
        c.U32("defaultReverb", at + 0x0C);
    }
    else if (type == 153)
    {
        c.I32("simSizeShift", at + 0x08);
        c.I32("diffusionPasses", at + 0x0C);
        c.F32s("simSettings", at + 0x10, 11);
    }
    else if (type == 154)
        c.Aids("digitModels", at + 0x08, 10);
    else
        return false;
    return true;
}

bool VisitLong(Codec& c, uint32_t at, uint32_t type)
{
    if (type == 1)
        VisitBackgroundCommand(c, at);
    else if (type == 16)
        VisitCutsceneCommand(c, at);
    else if (type == 18)
        VisitMovieCommand(c, at);
    else if (type == 25)
        VisitMusicCommand(c, at);
    else if (type == 39)
        VisitLightingCommand(c, at);
    else if (type == 44)
        VisitSkyModelCommand(c, at);
    else if (type == 83)
        VisitFogCommand(c, at);
    else if (type == 105)
        VisitCloudsCommand(c, at);
    else if (type == 114)
        VisitPollenCommand(c, at);
    else if (type == 115)
        VisitButterfliesCommand(c, at);
    else if (type == 122)
        VisitWindSpritesCommand(c, at);
    else if (type == 125)
        VisitWaterSheetCommand(c, at);
    else if (type == 126)
        VisitSecondLightCommand(c, at);
    else if (type == 127)
        VisitTurningPartCommand(c, at);
    else if (type == 133)
        VisitZoneCuesCommand(c, at);
    else if (type == 135)
        VisitShadowRangesCommand(c, at);
    else if (type == 150)
        VisitWaterLevelCommand(c, at);
    else if (type == 160)
        VisitWaterColoursCommand(c, at);
    else if (type == 167)
        VisitRandomMovieCommand(c, at);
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
        if (!IsBare(type) && !VisitOneWord(c, at, type) && !VisitShort(c, at, type) && !VisitNamed(c, at, type) &&
            !VisitLong(c, at, type))
            c.Fail("a script command of an unknown type");
        c.EndItem();
        if (size < kHeaderBytes)
            c.Fail("a script command without a size");
        at += size;
    }
    c.EndList();
}
} // namespace assets
