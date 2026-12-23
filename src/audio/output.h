#pragma once

#include <cstdint>
#include <memory>

namespace audio
{
// Plays the mixer's 5.1 at 48 kHz on the default device, mixed down to the speakers there are.
// Its thread calls the mixer whenever the device wants samples; with no device it runs at the same pace.
class Output
{
public:
    using MixFrame = void (*)(float* samples); // kFrameSamples of kMaxChannels channels, channel after channel

    Output();
    ~Output();
    Output(const Output&) = delete;
    Output& operator=(const Output&) = delete;

    bool Start(MixFrame mix);
    void Stop(); // waits for the thread, so not with the mixer's lock held
    bool IsRunning() const { return device != nullptr; }

private:
    struct Device;
    std::unique_ptr<Device> device;
};
} // namespace audio
