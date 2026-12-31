#pragma once

#include <cstddef>
#include <cstdint>
#include <memory>
#include <vector>

#include "audio/voices.h"

// The slots every effect of a voice has, in the order the game's own effects declare theirs (r1_audio_dsp.cpp).
// The last Release doesn't free it: its memory comes from the voice's allocator and goes with the voice.
class XAudioEffect
{
public:
    virtual int32_t AddRef() = 0;
    virtual int32_t Release() = 0;
    virtual int32_t GetInfo(XAudioEffectInfo* info) = 0;
    virtual int32_t GetParam(uint8_t index, uint32_t type, XAudioEffectParam* value) = 0;
    virtual int32_t SetParam(uint8_t index, uint32_t type, const float* value) = 0; // an XAudioEffectParam
    virtual int32_t GetContext(void** context) = 0;
    virtual int32_t Process(void* context) = 0; // in place; XAudioEffect_GetFrameBuffer gives the samples
};

// XAudioEffectInfo::flags's bits.
constexpr uint8_t kEffectInPlace = 3;
constexpr uint8_t kEffectToOutput = 6; // both bits: it has ProcessTo instead

// An effect that writes to another buffer than it reads from.
class XAudioOutputEffect : public XAudioEffect
{
public:
    // output has room for kMaxChannels; its channelCount says how many were written, 0 for none.
    virtual int32_t ProcessTo(const XAudioEffectBuffer& input, XAudioEffectBuffer* output) = 0;
};

namespace audio
{
// Gives a voice's effects their memory, 16-byte aligned and zeroed, and frees all of it with the voice.
class EffectAllocator final : public XAudioEffectAllocator
{
public:
    EffectAllocator() = default;
    EffectAllocator(const EffectAllocator&) = delete;
    EffectAllocator& operator=(const EffectAllocator&) = delete;
    virtual ~EffectAllocator();

    void vf0() override {}
    void vf1() override {}
    void vf2() override {}
    void vf3() override {}
    void vf4() override {}
    void* Allocate(uint32_t size) override;

private:
    std::vector<void*> blocks;
};

// A voice's effects in the order they run.
class EffectChain
{
public:
    EffectChain() = default;
    ~EffectChain();
    EffectChain(const EffectChain&) = delete;
    EffectChain& operator=(const EffectChain&) = delete;

    uint32_t GetCount() const { return static_cast<uint32_t>(slots.size()); }
    XAudioEffect* GetEffect(uint32_t index) const { return slots[index].effect; }
    bool IsEnabled(uint32_t index) const { return slots[index].enabled; }
    void SetEnabled(uint32_t index, bool enable) { slots[index].enabled = enable; }
    uint32_t GetTail() const; // the longest tail, in frames

    int32_t Add(const XAudioEffectTableEntry& entry, const XAudioEffectInit& init);
    // samples has room for kMaxChannels; an effect with an output of its own can change *channels.
    void Run(float* samples, uint32_t* channels);

private:
    struct Slot
    {
        XAudioEffect* effect;
        uint8_t flags;
        bool enabled;
    };
    EffectAllocator allocator;
    std::vector<Slot> slots;
    std::unique_ptr<float[]> output; // for the effects that need one
};
} // namespace audio
