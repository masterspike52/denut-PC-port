#include "video/movie_player.h"

#include <algorithm>
#include <atomic>
#include <condition_variable>
#include <cstring>
#include <deque>
#include <functional>
#include <memory>
#include <mutex>
#include <new>
#include <thread>
#include <utility>
#include <vector>

#include "audio/voices.h"
#include "game/display.h"
#include "game/global_shaders.h"
#include "libraries/d3d.h"
#include "libraries/xmedia.h"
#include "platform/platform.h"
#include "render/d3dx_shader.h"
#include "video/wmv_decoder.h"

namespace
{
constexpr int32_t kFail = static_cast<int32_t>(0x80004005);        // E_FAIL
constexpr int32_t kOutOfMemory = static_cast<int32_t>(0x8007000E); // E_OUTOFMEMORY
constexpr int32_t kInvalidArg = static_cast<int32_t>(0x80070057);  // E_INVALIDARG

// XMEDIA_PLAYER_STATUS
constexpr int32_t kIdle = 1;
constexpr int32_t kBuffering = 2;
constexpr int32_t kPlaying = 3;
constexpr int32_t kPaused = 5;
constexpr int32_t kStopped = 7;

// XMEDIA_CALLBACK_TYPE
constexpr int32_t kEndOfFrame = 1;
constexpr int32_t kStateChange = 2;
constexpr int32_t kBeginScene = 3;
constexpr int32_t kEndScene = 4;

constexpr uint32_t kPlanes = 3;
constexpr uint32_t kFormatL8 = 0x28000002;
constexpr uint32_t kTypeTexture = 3;  // D3DRTYPE_TEXTURE
constexpr uint32_t kTriangleList = 4; // D3DPT_TRIANGLELIST
constexpr uint32_t kMostLinesOfBt601 = 576;

constexpr size_t kMostFrames = 12;      // decoded ahead
constexpr int32_t kShownAgain = 38;     // a frame this many milliseconds early is shown once more
constexpr int32_t kPausedWait = 33;
constexpr int32_t kWaitSlack = 5;
constexpr double kMostDrift = 30.0;     // milliseconds that the clock may be off the sound
constexpr int64_t kMostGap = video::kTicksPerSecond / 25;

struct MovieVertex
{
    float x, y, z;
    float u, v;
};

constexpr D3DVertexElement kMovieElements[] = {
    {0, 0, 0x2A23B9, 0, 0, 0, 0},  // POSITION
    {0, 12, 0x2C23A5, 0, 5, 0, 0}, // TEXCOORD0
    {0xFF, 0, 0xFFFFFFFF, 0, 0, 0, 0},
};

// Made with the first movie and kept for good.
struct MovieShaders
{
    D3DVertexDeclaration* declaration = nullptr;
    D3DVertexShader* vertex = nullptr;
    D3DPixelShader* bt601 = nullptr; // unk_8206BC20
    D3DPixelShader* bt709 = nullptr; // unk_8206BDE8
};

const MovieShaders& Shaders()
{
    static const MovieShaders shaders{D3DDevice_CreateVertexDeclaration(kMovieElements),
                                      render::MakeVertexShader("picture_vertex.Movie"),
                                      render::MakePixelShader("picture_pixel.Movie601"),
                                      render::MakePixelShader("picture_pixel.Movie709")};
    return shaders;
}

double Milliseconds(int64_t ticks)
{
    return static_cast<double>(ticks) * 1000.0 / static_cast<double>(video::kTicksPerSecond);
}

double Now()
{
    return static_cast<double>(platform::QueryCounter()) * 1000.0 / static_cast<double>(platform::QueryFrequency());
}

// The player of XMedia2CreateXmvPlayerFromMemory. A thread of its own decodes a few frames ahead and queues the sound;
// all else happens on the threads that call it, one at a time.
class MoviePlayer
{
public:
    explicit MoviePlayer(D3DDevice* device) : m_device(device)
    {
        FitScreen();
    }
    MoviePlayer(const MoviePlayer&) = delete;
    MoviePlayer& operator=(const MoviePlayer&) = delete;

    // Once this returns, the source's data isn't needed any more.
    bool Open(const video::MovieSource& source)
    {
        m_thread = std::thread(&MoviePlayer::DecodeThread, this, source);
        std::unique_lock lock(m_mutex);
        m_changed.wait(lock, [this] { return m_opened; });
        if (!m_info.width)
            return false;
        MakeVoice();
        return true;
    }

    void AddRef()
    {
        ++m_references;
    }

    void Release()
    {
        if (!--m_references)
            delete this;
    }

    const video::MovieInfo& Info() const
    {
        return m_info;
    }
    int32_t Status() const
    {
        return m_status;
    }
    int32_t Time() const
    {
        return static_cast<int32_t>(m_time);
    }
    void* Voice() const
    {
        return m_voice;
    }

    void SetCallback(int32_t type, void (*function)(void* context), void* context)
    {
        if (type >= kEndOfFrame && type <= kEndScene)
            m_callbacks[type - kEndOfFrame] = {function, context};
    }

    void SetRectangle(const int32_t* rectangle)
    {
        if (rectangle)
            std::copy_n(rectangle, 4, m_rectangle);
        else
            FitScreen();
    }

    int32_t Pause()
    {
        if (m_status != kPlaying)
            return kFail;
        AdvanceClock();
        ++m_pauses;
        PauseSound(true);
        return 0;
    }

    int32_t Resume()
    {
        if (m_status != kPaused)
            return kFail;
        AdvanceClock();
        if (m_pauses && !--m_pauses && m_clockRuns)
            PauseSound(false);
        return 0;
    }

    void Stop()
    {
        m_stopping = true;
        PauseSound(true);
    }

    // 0x82A778A8 with the player's own renderer
    int32_t RenderNextFrame(uint32_t flags, int32_t* time)
    {
        return NextFrame(flags, time, [this](const video::MovieFrame& frame) { return Draw(frame); });
    }

    // 0x82A778A8 with a destination
    int32_t CopyNextFrame(XMediaVideoFrame* destination)
    {
        if (destination->format != 1)
            return kInvalidArg;
        return NextFrame(destination->flags, &destination->timeUntilDue, [&](const video::MovieFrame& frame)
                         { return CopyPlanes(frame, destination->planes, destination->planePitches); });
    }

private:
    struct Callback
    {
        void (*function)(void* context) = nullptr;
        void* context = nullptr;
    };
    using Show = std::function<int32_t(const video::MovieFrame&)>;

    ~MoviePlayer()
    {
        {
            const std::lock_guard lock(m_mutex);
            m_quit = true;
        }
        m_changed.notify_all();
        if (m_thread.joinable())
            m_thread.join();
        audio::DestroyPcmVoice(m_voice);
        for (uint32_t i = 0; i < kPlanes; ++i)
        {
            if (!m_textures[i])
                continue;
            if (m_device->boundTextures[i] == m_textures[i])
                D3DDevice_SetTexture(m_device, i, nullptr, 0x80000000ull >> i);
            D3DResource_Release(m_textures[i]);
        }
    }

    void Notify(int32_t type)
    {
        const Callback callback = m_callbacks[type - kEndOfFrame];
        if (callback.function)
            callback.function(callback.context);
    }

    void SetStatus(int32_t status)
    {
        if (m_status.exchange(status) != status)
            Notify(kStateChange);
    }

    void MakeVoice()
    {
        audio::DestroyPcmVoice(m_voice);
        m_voice = m_info.channels ? audio::CreatePcmVoice(m_info.channels, m_info.sampleRate) : nullptr;
    }

    void PauseSound(bool paused)
    {
        if (m_voice)
            audio::PausePcmVoice(m_voice, paused);
    }

    // 0x82A761B0: from the beginning, whatever it did before.
    void Start()
    {
        {
            std::unique_lock lock(m_mutex);
            m_cancel = true;
            m_changed.notify_all();
            m_changed.wait(lock, [this] { return !m_decoding; });
            m_cancel = false;
            m_ended = false;
            m_frames.clear();
        }
        if (std::exchange(m_started, true))
            MakeVoice();
        m_stopping = false;
        m_pauses = 0;
        m_shown = false;
        m_clockRuns = false;
        m_time = 0.0;
        m_uploaded = nullptr;
        SetStatus(kBuffering);
        {
            const std::lock_guard lock(m_mutex);
            m_decoding = true;
        }
        m_changed.notify_all();
    }

    int32_t End()
    {
        PauseSound(true);
        SetStatus(kStopped);
        return kMovieEnded;
    }

    // Real time, set to the sound's whenever they've drifted apart; it runs on when there's none to hear.
    void AdvanceClock()
    {
        const double now = Now();
        const double passed = now - std::exchange(m_lastTime, now);
        if (!m_clockRuns || m_pauses)
            return;
        m_time += passed;
        if (!m_voice || !audio::PcmFramesQueued(m_voice))
            return;
        const double heard = static_cast<double>(audio::PcmFramesPlayed(m_voice)) * 1000.0 / m_info.sampleRate;
        if (heard > m_time + kMostDrift || heard < m_time - kMostDrift)
            m_time = heard;
    }

    void DropFrame() // with the lock held
    {
        m_spare.push_back(std::move(m_frames.front().pixels));
        m_frames.pop_front();
        m_uploaded = nullptr;
    }

    // Waits for a frame, shows it, and unless it's early or the movie paused, waits until it's due and is done with it.
    // The first call only shows the frame: the clock and the sound start with the second, however much later that is.
    int32_t NextFrame(uint32_t flags, int32_t* timeToPresent, const Show& show)
    {
        m_loop = (flags & kMovieLoop) != 0;
        if (m_status == kIdle || m_status == kStopped)
            Start();
        AdvanceClock();
        if (m_shown && !m_clockRuns && !m_pauses)
        {
            m_clockRuns = true;
            PauseSound(false);
        }
        const video::MovieFrame* next = nullptr;
        for (bool restarted = false;; restarted = true)
        {
            if (m_stopping)
                return End();
            SetStatus(m_pauses ? kPaused : kPlaying);
            std::unique_lock lock(m_mutex);
            if ((flags & kMovieNoSync) && m_frames.empty() && !m_ended)
                return kMovieNoData;
            m_changed.wait(lock, [this] { return !m_frames.empty() || m_ended; });
            while (m_clockRuns && !m_pauses && m_frames.size() > 1 && Milliseconds(m_frames[1].time) <= m_time)
                DropFrame(); // too late to be seen
            if (!m_frames.empty())
            {
                next = &m_frames.front(); // only this side takes frames out, so it stays where it is
                break;
            }
            lock.unlock();
            if (!(flags & kMovieLoop) || restarted)
                return End();
            Start();
        }
        m_changed.notify_all();

        const video::MovieFrame& frame = *next;
        const int32_t result = show(frame);
        if (result < 0)
            return result;

        AdvanceClock();
        int32_t wait = static_cast<int32_t>(Milliseconds(frame.time) - m_time);
        if (!m_clockRuns)
        {
            m_shown = true;
            wait = 0;
        }
        else if ((flags & kMovieRepeatFrame) || wait > kShownAgain)
        {
            wait = 0;
        }
        else if (m_pauses)
        {
            wait = kPausedWait;
        }
        else
        {
            {
                const std::lock_guard lock(m_mutex);
                DropFrame();
            }
            m_changed.notify_all();
        }
        if (!(flags & kMovieNoSync) && wait > kWaitSlack)
        {
            platform::SleepThread(static_cast<uint32_t>(wait - kWaitSlack));
            wait = 0;
        }
        if (timeToPresent)
            *timeToPresent = wait;
        Notify(kEndOfFrame);
        return 0;
    }

    uint32_t WidthOf(uint32_t plane) const
    {
        return plane ? m_info.width / 2 : m_info.width;
    }
    uint32_t HeightOf(uint32_t plane) const
    {
        return plane ? m_info.height / 2 : m_info.height;
    }

    int32_t CopyPlanes(const video::MovieFrame& frame, void* const (&planes)[kPlanes],
                       const uint32_t (&pitches)[kPlanes]) const
    {
        const uint8_t* source = frame.pixels.data();
        for (uint32_t i = 0; i < kPlanes; ++i)
        {
            const uint32_t width = WidthOf(i);
            auto* row = static_cast<uint8_t*>(planes[i]);
            if (!row || pitches[i] < width)
                return kInvalidArg;
            for (uint32_t y = 0; y < HeightOf(i); ++y, row += pitches[i], source += width)
                std::memcpy(row, source, width);
        }
        return 0;
    }

    int32_t Upload(const video::MovieFrame& frame)
    {
        if (m_uploaded == &frame)
            return 0;
        void* planes[kPlanes];
        uint32_t pitches[kPlanes];
        for (uint32_t i = 0; i < kPlanes; ++i)
        {
            if (!m_textures[i])
                m_textures[i] = D3DDevice_CreateTexture(WidthOf(i), HeightOf(i), 1, 1, 0, kFormatL8, 0, kTypeTexture);
            if (!m_textures[i])
                return kOutOfMemory;
        }
        for (uint32_t i = 0; i < kPlanes; ++i)
        {
            D3DDevice_SetTexture(m_device, i, nullptr, 0x80000000ull >> i);
            D3DLockedRect locked = {};
            D3DTexture_LockRect(m_textures[i], 0, &locked, nullptr, 0);
            planes[i] = locked.bits;
            pitches[i] = static_cast<uint32_t>(locked.pitch);
        }
        const int32_t result = CopyPlanes(frame, planes, pitches);
        for (D3DTexture* const texture : m_textures)
            Common_util_8263E888(texture, 0);
        if (result >= 0)
            m_uploaded = &frame;
        return result;
    }

    // 0x82A6A4C0. The states it changes stay changed, as on the Xbox.
    int32_t Draw(const video::MovieFrame& frame)
    {
        const MovieShaders& shaders = Shaders();
        const int32_t result = Upload(frame);
        if (result < 0)
            return result;
        Notify(kBeginScene);
        D3DDevice_SetVertexShader(m_device, shaders.vertex);
        D3DDevice_SetPixelShader(m_device, m_info.height <= kMostLinesOfBt601 ? shaders.bt601 : shaders.bt709);
        m_device->vertexDeclaration = shaders.declaration;
        m_device->dirtyStates |= 0x80000;
        for (uint32_t i = 0; i < kPlanes; ++i)
        {
            D3DDevice_SetTexture(m_device, i, m_textures[i], 0x80000000ull >> i);
            m_device->fetchConstants[i][0] = (m_device->fetchConstants[i][0] & ~0xFC00u) | 0x4800u; // clamps
            m_device->dirtyFetchConstants |= 0x80000000ull >> i;
            D3DDevice_SetSamplerMinFilter(m_device, i, 1);
            D3DDevice_SetSamplerMagFilter(m_device, i, 1);
        }
        m_device->depthEnabled = 0; // 0x82635740, no depth test
        m_device->depthStencil &= ~2u;
        m_device->dirtyStates |= 0x20800;
        m_device->rasterMode &= ~7u; // 0x8225D168, no culling
        m_device->dirtyStates |= 0x40;
        Game_util_821D53E8(m_device, 0);

        const float left = static_cast<float>(m_rectangle[0]);
        const float top = static_cast<float>(m_rectangle[1]);
        const float right = static_cast<float>(m_rectangle[2]);
        const float bottom = static_cast<float>(m_rectangle[3]);
        const MovieVertex vertices[] = {
            {left, top, 0.0f, 0.0f, 0.0f},    {right, top, 0.0f, 1.0f, 0.0f}, {left, bottom, 0.0f, 0.0f, 1.0f},
            {left, bottom, 0.0f, 0.0f, 1.0f}, {right, top, 0.0f, 1.0f, 0.0f}, {right, bottom, 0.0f, 1.0f, 1.0f},
        };
        D3DDevice_DrawVerticesUP(m_device, kTriangleList, static_cast<uint32_t>(std::size(vertices)), vertices,
                                 sizeof(MovieVertex));
        Notify(kEndScene);
        return 0;
    }

    // 0x82A691D0: as large as the screen allows, in the middle.
    void FitScreen()
    {
        platform::VideoMode mode = {};
        platform::GetVideoMode(&mode);
        const float width = static_cast<float>(g_displaySettings.width);
        const float height = static_cast<float>(g_displaySettings.height);
        const float pixels = (mode.wideScreen ? 1.7777778f : 1.3333334f) / (width / height);
        const float movieWidth = static_cast<float>(m_info.width ? m_info.width : g_displaySettings.width);
        const float movieHeight = static_cast<float>(m_info.height ? m_info.height : g_displaySettings.height);
        float usedWidth = width;
        float usedHeight = height;
        if (width * pixels / height <= movieWidth / movieHeight)
            usedHeight = movieHeight * (width * pixels) / movieWidth;
        else
            usedWidth = movieWidth * height / movieHeight / pixels;
        const float x = (width - usedWidth) * 0.5f;
        const float y = (height - usedHeight) * 0.5f;
        m_rectangle[0] = static_cast<int32_t>(x);
        m_rectangle[1] = static_cast<int32_t>(y);
        m_rectangle[2] = static_cast<int32_t>(x + usedWidth);
        m_rectangle[3] = static_cast<int32_t>(y + usedHeight);
    }

    void DecodeThread(video::MovieSource source)
    {
        const std::unique_ptr<video::WmvDecoder> decoder = video::OpenWmv(source);
        std::unique_lock lock(m_mutex);
        if (decoder)
        {
            m_info = decoder->Info();
            FitScreen();
        }
        m_opened = true;
        m_changed.notify_all();
        if (!decoder)
            return;
        for (bool again = false;; again = true)
        {
            m_changed.wait(lock, [this] { return m_quit || m_decoding; });
            if (m_quit)
                return;
            lock.unlock();
            if (!again || decoder->Rewind())
                Decode(*decoder);
            lock.lock();
            m_decoding = false;
            m_ended = true;
            m_changed.notify_all();
        }
    }

    // Until the end, or for good when it loops: each time around, the times go on from the last one's.
    void Decode(video::WmvDecoder& decoder)
    {
        const int64_t frameTime =
            static_cast<int64_t>(static_cast<double>(video::kTicksPerSecond) / static_cast<double>(m_info.frameRate));
        int64_t start = 0;
        int64_t end = 0;
        uint64_t queued = 0; // sound frames
        bool any = false;
        video::MovieSound sound = {};
        for (;;)
        {
            video::MovieFrame frame = {};
            {
                std::unique_lock lock(m_mutex);
                m_changed.wait(lock, [this] { return m_quit || m_cancel || m_frames.size() < kMostFrames; });
                if (m_quit || m_cancel)
                    return;
                if (!m_spare.empty())
                {
                    frame.pixels = std::move(m_spare.back());
                    m_spare.pop_back();
                }
            }
            switch (decoder.Read(&frame, &sound))
            {
            case video::MovieData::Video:
            {
                any = true;
                frame.time += start;
                end = std::max(end, frame.time + frameTime);
                const std::lock_guard lock(m_mutex);
                m_frames.push_back(std::move(frame));
                m_changed.notify_all();
                break;
            }
            case video::MovieData::Sound:
                QueueSound(sound, start + sound.time, &queued);
                end = std::max(end, TimeOfSound(queued));
                break;
            case video::MovieData::End:
                if (!m_loop || !any || !decoder.Rewind())
                    return;
                any = false;
                start = end;
                break;
            }
            Recycle(&frame);
        }
    }

    void Recycle(video::MovieFrame* frame)
    {
        if (frame->pixels.empty())
            return;
        const std::lock_guard lock(m_mutex);
        m_spare.push_back(std::move(frame->pixels));
    }

    int64_t TimeOfSound(uint64_t frames) const
    {
        return static_cast<int64_t>(frames * static_cast<uint64_t>(video::kTicksPerSecond) / m_info.sampleRate);
    }

    // What the voice has played is the movie's time, so gaps in the sound are filled with silence.
    void QueueSound(const video::MovieSound& sound, int64_t time, uint64_t* queued)
    {
        if (!m_voice)
            return;
        const int64_t gap = time - TimeOfSound(*queued);
        if (gap > kMostGap)
        {
            const auto frames =
                static_cast<uint32_t>(static_cast<uint64_t>(gap) * m_info.sampleRate / video::kTicksPerSecond);
            const std::vector<int16_t> silence(size_t{frames} * m_info.channels);
            audio::QueuePcm(m_voice, silence.data(), frames);
            *queued += frames;
        }
        const auto frames = static_cast<uint32_t>(sound.samples.size() / m_info.channels);
        audio::QueuePcm(m_voice, sound.samples.data(), frames);
        *queued += frames;
    }

    D3DDevice* const m_device;
    std::atomic<uint32_t> m_references = 1;
    video::MovieInfo m_info = {}; // set before Open returns
    void* m_voice = nullptr;      // changed only while nothing decodes
    Callback m_callbacks[4];
    int32_t m_rectangle[4] = {};
    D3DTexture* m_textures[kPlanes] = {};
    const video::MovieFrame* m_uploaded = nullptr; // the frame that the textures have

    std::atomic<int32_t> m_status = kIdle;
    std::atomic<bool> m_loop = false;
    std::atomic<bool> m_stopping = false;
    bool m_started = false;
    uint32_t m_pauses = 0;
    bool m_shown = false; // the first frame, by the first call
    bool m_clockRuns = false;
    double m_time = 0.0; // of the movie, in milliseconds
    double m_lastTime = 0.0;

    std::mutex m_mutex;
    std::condition_variable m_changed;
    std::deque<video::MovieFrame> m_frames;
    std::vector<std::vector<uint8_t>> m_spare; // pixels to use again
    bool m_opened = false;
    bool m_decoding = false;
    bool m_cancel = false;
    bool m_ended = false;
    bool m_quit = false;
    std::thread m_thread;
};

MoviePlayer& PlayerOf(void* player)
{
    return *static_cast<MoviePlayer*>(player);
}

int32_t MakePlayer(D3DDevice* device, const video::MovieSource& source, void** player)
{
    *player = nullptr;
    auto* const made = new (std::nothrow) MoviePlayer(device);
    if (!made)
        return kOutOfMemory;
    if (!made->Open(source))
    {
        made->Release();
        return kFail;
    }
    *player = made;
    return 0;
}
} // namespace

// 0x82A68950
int32_t UsesStr_debug_helper(D3DDevice* device, const char* path, void** player)
{
    video::MovieSource source;
    source.path = platform::HostPath(path);
    return MakePlayer(device, source, player);
}

// 0x82A68998
int32_t XMedia2CreateXmvPlayerFromMemory(D3DDevice* device, void* data, uint32_t size, void** player)
{
    video::MovieSource source;
    source.data = data;
    source.size = size;
    return data ? MakePlayer(device, source, player) : kInvalidArg;
}

// 0x82A67AD0
int32_t CommonSharedVideo_vf4_helper_82A67AD0(void* player)
{
    PlayerOf(player).AddRef();
    return 0;
}

// 0x82A67AE0
void XMedia2Player_Release(void* player)
{
    PlayerOf(player).Release();
}

// 0x82A67AF0
int32_t XuiVideo_shared_helper(void* player, XMediaVideoFrame* destination)
{
    return PlayerOf(player).CopyNextFrame(destination);
}

// 0x82A67B00
int32_t Game_util_82A67B00(void* player, void* flags, void* timeUntilDue)
{
    return PlayerOf(player).RenderNextFrame(static_cast<uint32_t>(reinterpret_cast<uintptr_t>(flags)),
                                            static_cast<int32_t*>(timeUntilDue));
}

// 0x82A67B10
void Movie_shared(void* player, const void* rectangle)
{
    PlayerOf(player).SetRectangle(static_cast<const int32_t*>(rectangle));
}

// 0x82A67BF8
int32_t XMedia2Player_Release_82A67BF8(void* player, XMediaVideoDescriptor* descriptor)
{
    const video::MovieInfo& info = PlayerOf(player).Info();
    *descriptor = {info.width, info.height, info.frameRate, info.duration};
    return 0;
}

// 0x82A67D48
int32_t Common_util_helper_82A67D48(void* player, int32_t)
{
    PlayerOf(player).Stop();
    return 0;
}

// 0x82A67D58
int32_t World_util_82A67D58(void* player, XMediaPlayerStatus* status)
{
    status->state = PlayerOf(player).Status();
    status->time = PlayerOf(player).Time();
    return 0;
}

// 0x82A67DC0
void Common_util_82A67DC0(void* player, int32_t slot, void (*callback)(void* context), void* context)
{
    PlayerOf(player).SetCallback(slot, callback, context);
}

// 0x8269BD28
int32_t XuiVideo_util(void* player)
{
    return PlayerOf(player).Pause();
}

// 0x8269BD38
int32_t XuiVideo_util_8269BD38(void* player)
{
    return PlayerOf(player).Resume();
}

// 0x82A6D190. Null for a movie without sound.
int32_t Class8206C208_vf26(void* player, void** voice)
{
    *voice = PlayerOf(player).Voice();
    return 0;
}
