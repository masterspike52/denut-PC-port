#include "audio/output.h"

#include <algorithm>
#include <cstring>
#include <future>
#include <thread>
#include <utility>

#include "audio/voices.h"
#include "platform/platform.h"

#pragma warning(push, 0)
#include "thirdparty/miniaudio/miniaudio.h"
#pragma warning(pop)

namespace audio
{
namespace
{
constexpr float kHalfPower = 0.70710678f;

enum Speaker : uint32_t
{
    kLeft,
    kRight,
    kCenter,
    kLfe,
    kBackLeft,
    kBackRight,
};
} // namespace

struct Output::Device
{
    ma_device device;
    MixFrame mix = nullptr;
    uint32_t channels = 0;
    float gains[MA_MAX_CHANNELS][kMaxChannels] = {}; // of the mix's channels in each of the device's
    bool threadReady = false;
    uint32_t at = kFrameSamples; // the next sample of the mixed frame
    float samples[kMaxChannels * kFrameSamples] = {};

    // miniaudio's set-up initialises COM on its thread and its clean-up undoes that, so both run on this one.
    std::thread keeper;
    std::promise<void> stop;

    bool Open();
    void SetGains(const ma_channel* map);
    void Play(float* out, uint32_t count);
};

bool Output::Device::Open()
{
    ma_device_config config = ma_device_config_init(ma_device_type_playback);
    config.playback.format = ma_format_f32;
    config.playback.channels = 0; // the device's own
    config.sampleRate = kMixRate;
    config.pUserData = this;
    config.dataCallback = [](ma_device* from, void* out, const void*, ma_uint32 count) {
        static_cast<Device*>(from->pUserData)->Play(static_cast<float*>(out), count);
    };
    // Without a context miniaudio tries each backend in turn, and the last is one that plays to nothing.
    if (ma_device_init(nullptr, &config, &device) != MA_SUCCESS)
        return false;
    channels = device.playback.channels;
    SetGains(device.playback.channelMap);
    if (ma_device_start(&device) == MA_SUCCESS)
        return true;
    ma_device_uninit(&device);
    return false;
}

// 5.1 on fewer speakers: the centre goes to both fronts and the backs to the nearest pair, each at half power.
// The LFE is left out, as Dolby's downmix does.
void Output::Device::SetGains(const ma_channel* map)
{
    const auto find = [&](ma_channel speaker) {
        const ma_channel* const found = std::find(map, map + channels, speaker);
        return found != map + channels ? static_cast<int32_t>(found - map) : -1;
    };
    if (channels == 1)
    {
        gains[0][kLeft] = gains[0][kRight] = kHalfPower;
        gains[0][kCenter] = 1.0f;
        gains[0][kBackLeft] = gains[0][kBackRight] = 0.5f;
        return;
    }
    int32_t left = find(MA_CHANNEL_FRONT_LEFT);
    int32_t right = find(MA_CHANNEL_FRONT_RIGHT);
    if (left < 0 || right < 0)
    {
        left = 0;
        right = 1;
    }
    gains[left][kLeft] = 1.0f;
    gains[right][kRight] = 1.0f;

    const int32_t center = find(MA_CHANNEL_FRONT_CENTER);
    if (center >= 0)
        gains[center][kCenter] = 1.0f;
    else
        gains[left][kCenter] = gains[right][kCenter] = kHalfPower;

    const int32_t lfe = find(MA_CHANNEL_LFE);
    if (lfe >= 0)
        gains[lfe][kLfe] = 1.0f;

    // 5.1's surrounds are the side speakers where there are any.
    int32_t backLeft = find(MA_CHANNEL_SIDE_LEFT);
    int32_t backRight = find(MA_CHANNEL_SIDE_RIGHT);
    if (backLeft < 0 || backRight < 0)
    {
        backLeft = find(MA_CHANNEL_BACK_LEFT);
        backRight = find(MA_CHANNEL_BACK_RIGHT);
    }
    const bool backs = backLeft >= 0 && backRight >= 0;
    gains[backs ? backLeft : left][kBackLeft] = backs ? 1.0f : kHalfPower;
    gains[backs ? backRight : right][kBackRight] = backs ? 1.0f : kHalfPower;
}

void Output::Device::Play(float* out, uint32_t count)
{
    if (!threadReady)
    {
        platform::FlushDenormals();
        threadReady = true;
    }
    while (count > 0)
    {
        if (at == kFrameSamples)
        {
            mix(samples);
            at = 0;
        }
        const uint32_t step = std::min(count, kFrameSamples - at);
        std::memset(out, 0, size_t{step} * channels * sizeof(float));
        for (uint32_t speaker = 0; speaker < channels; ++speaker)
        {
            for (uint32_t channel = 0; channel < kMaxChannels; ++channel)
            {
                const float gain = gains[speaker][channel];
                if (gain == 0.0f)
                    continue;
                const float* const from = samples + size_t{channel} * kFrameSamples + at;
                for (uint32_t i = 0; i < step; ++i)
                    out[size_t{i} * channels + speaker] += from[i] * gain;
            }
        }
        out += size_t{step} * channels;
        at += step;
        count -= step;
    }
}

Output::Output() = default;

Output::~Output()
{
    Stop();
}

bool Output::Start(MixFrame mix)
{
    auto started = std::make_unique<Device>();
    started->mix = mix;
    std::promise<bool> opened;
    std::future<bool> result = opened.get_future();
    started->keeper = std::thread([kept = started.get(), answer = std::move(opened)]() mutable {
        const bool open = kept->Open();
        answer.set_value(open);
        if (!open)
            return;
        kept->stop.get_future().wait();
        ma_device_uninit(&kept->device);
    });
    if (!result.get())
    {
        started->keeper.join();
        return false;
    }
    device = std::move(started);
    return true;
}

void Output::Stop()
{
    if (!device)
        return;
    device->stop.set_value();
    device->keeper.join();
    device.reset();
}
} // namespace audio
