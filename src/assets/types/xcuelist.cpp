#include "assets/record_types.h"

// The cue list: AudioSystemData in game/r1_audio.h, which AudioSystem_c::LoadSystemData reads.
namespace assets
{
namespace
{
constexpr uint32_t kVariableBytes = 0x0C;
constexpr uint32_t kWavebankBytes = 0x10;
constexpr uint32_t kSoundbankBytes = 0x18;
constexpr uint32_t kCueBytes = 0xB4;
constexpr uint32_t kPairBytes = 0x08;
constexpr uint32_t kParamBytes = 0x10;

// AudioVariableInit.
void VisitVariable(Codec& c, uint32_t at)
{
    c.PointerText("name", at);
    c.F32("value", at + 0x04);
    c.U8("hasDefault", at + 0x08);
}

// AudioWavebankDesc. Its id is the wavebank asset's.
void VisitWavebank(Codec& c, uint32_t at)
{
    c.PointerText("name", at);
    c.PointerText("fileName", at + 0x04);
    c.Aid("id", at + 0x08);
    c.U8("isStreamed", at + 0x0C);
    c.U8("needsSectorAlignment", at + 0x0D);
}

void VisitName(Codec& c, uint32_t at)
{
    c.PointerText("name", at);
}

// AudioCuePair.
void VisitPair(Codec& c, uint32_t at)
{
    c.F32("distance", at);
    c.F32("volume", at + 0x04);
}

// AudioCueParamDesc.
void VisitParam(Codec& c, uint32_t at)
{
    c.PointerText("category", at);
    c.F32("targetVolume", at + 0x04);
    c.F32("fadeInTime", at + 0x08);
    c.F32("fadeOutTime", at + 0x0C);
}

// AudioCueDesc.
void VisitCue(Codec& c, uint32_t at)
{
    c.PointerText("soundbankCueName", at);
    c.PointerText("name", at + 0x04);
    c.U32("id", at + 0x08);
    const uint32_t wavebanks = c.U16("wavebankCount", at + 0x0C);
    c.PointerAids("wavebankIds", at + 0x10, wavebanks);
    c.F32("minDistance", at + 0x14);
    c.F32("maxDistance", at + 0x18);
    c.PointerText("unk1C", at + 0x1C);
    c.U32("priority", at + 0x20);
    c.U16("unk24", at + 0x24);
    c.U16("channelCount", at + 0x26);
    c.U8("isInteractive", at + 0x28);
    c.F32("interactiveValue", at + 0x2C);
    c.PointerText("interactiveSlider", at + 0x30);
    c.U32("loudness", at + 0x34);
    c.U32("coneLoudness", at + 0x38);
    c.U32s("sends", at + 0x3C, 8);
    c.U32s("sendLevels", at + 0x5C, 5);
    const uint32_t names = c.U32("sliderCount", at + 0x70);
    c.PointerList("sliders", at + 0x74, names, 4, VisitName);
    const uint32_t pairs = c.U32("distancePointCount", at + 0x78);
    c.PointerList("distanceCurve", at + 0x7C, pairs, kPairBytes, VisitPair);
    const uint32_t params = c.U32("duckCount", at + 0x80);
    c.PointerList("ducks", at + 0x84, params, kParamBytes, VisitParam);
    c.U32s("specialEffect", at + 0x88, 5);
    c.U32("flags", at + 0x9C);
    c.U32s("lowPassSettings", at + 0xA0, 4);
    c.F32("filterScale", at + 0xB0);
}

// AudioSoundbankDesc. soundbankData is an XACT file image, which names its own byte order and is kept as it is.
void VisitSoundbank(Codec& c, uint32_t at)
{
    const uint32_t bytes = c.U32("dataSize", at);
    c.PointerU8s("soundbankData", at + 0x04, bytes);
    c.PointerText("name", at + 0x08);
    c.U32("id", at + 0x0C);
    const uint32_t cues = c.U32("cueCount", at + 0x10);
    c.PointerList("cues", at + 0x14, cues, kCueBytes, VisitCue);
}
} // namespace

void VisitXCueList(Codec& c, uint32_t at)
{
    const uint32_t bytes = c.U32("settingsSize", at);
    c.PointerU8s("settings", at + 0x04, bytes); // the XACT global settings, a file image too
    const uint32_t variables = c.U32("variableCount", at + 0x08);
    c.PointerList("variables", at + 0x0C, variables, kVariableBytes, VisitVariable);
    const uint32_t wavebanks = c.U32("wavebankCount", at + 0x10);
    c.PointerList("wavebanks", at + 0x14, wavebanks, kWavebankBytes, VisitWavebank);
    const uint32_t soundbanks = c.U32("soundbankCount", at + 0x18);
    c.PointerList("soundbanks", at + 0x1C, soundbanks, kSoundbankBytes, VisitSoundbank);
}
} // namespace assets
