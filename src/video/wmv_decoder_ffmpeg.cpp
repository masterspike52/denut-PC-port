#include "video/wmv_decoder.h"

extern "C"
{
#include <libavcodec/avcodec.h>
#include <libavformat/avformat.h>
#include <libavutil/imgutils.h>
}

#include <algorithm>
#include <cmath>
#include <cstring>
#include <deque>
#include <utility>

#include "platform/paths.h"

namespace video
{
namespace
{
constexpr AVRational kTicks = {1, static_cast<int>(kTicksPerSecond)};
constexpr float kUsualFrameRate = 30.0f;
constexpr int kReadBytes = 64 * 1024;

struct CloseFormat
{
    void operator()(AVFormatContext* format) const { avformat_close_input(&format); }
};
struct FreeCodec
{
    void operator()(AVCodecContext* codec) const { avcodec_free_context(&codec); }
};
struct FreeFrame
{
    void operator()(AVFrame* frame) const { av_frame_free(&frame); }
};
struct FreePacket
{
    void operator()(AVPacket* packet) const { av_packet_free(&packet); }
};
struct FreeReader
{
    void operator()(AVIOContext* reader) const
    {
        av_freep(&reader->buffer);
        avio_context_free(&reader);
    }
};

// A movie that's in memory already.
struct Memory
{
    std::vector<uint8_t> bytes;
    int64_t place = 0;
};

int ReadMemory(void* raw, uint8_t* out, int size)
{
    auto* const memory = static_cast<Memory*>(raw);
    const int64_t left = static_cast<int64_t>(memory->bytes.size()) - memory->place;
    const auto count = static_cast<int>(std::min<int64_t>(size, left));
    if (count <= 0)
        return AVERROR_EOF;
    std::memcpy(out, memory->bytes.data() + memory->place, static_cast<size_t>(count));
    memory->place += count;
    return count;
}

int64_t SeekMemory(void* raw, int64_t offset, int from)
{
    auto* const memory = static_cast<Memory*>(raw);
    const auto size = static_cast<int64_t>(memory->bytes.size());
    if (from & AVSEEK_SIZE)
        return size;
    const int whence = from & ~AVSEEK_FORCE;
    const int64_t to = offset + (whence == SEEK_CUR ? memory->place : whence == SEEK_END ? size : 0);
    if (to < 0 || to > size)
        return AVERROR(EINVAL);
    memory->place = to;
    return to;
}

class Decoder final : public WmvDecoder
{
public:
    bool Open(const MovieSource& source)
    {
        AVFormatContext* format = avformat_alloc_context();
        if (!format)
            return false;
        if (source.data)
        {
            const auto* const bytes = static_cast<const uint8_t*>(source.data);
            m_memory.bytes.assign(bytes, bytes + source.size);
            auto* const buffer = static_cast<unsigned char*>(av_malloc(kReadBytes));
            m_reader.reset(avio_alloc_context(buffer, kReadBytes, 0, &m_memory, ReadMemory, nullptr, SeekMemory));
            format->pb = m_reader.get();
        }
        const std::string path = source.data ? std::string() : platform::NativePath(source.path);
        if (avformat_open_input(&format, path.c_str(), av_find_input_format("asf"), nullptr) < 0)
            return false; // which has freed it
        m_format.reset(format);
        m_frame.reset(av_frame_alloc());
        if (!m_frame ||!OpenStream(AVMEDIA_TYPE_VIDEO, &m_video) || !ReadVideoInfo())
            return false;
        if (OpenStream(AVMEDIA_TYPE_AUDIO, &m_sound))
        {
            m_info.channels = static_cast<uint32_t>(m_sound.codec->ch_layout.nb_channels);
            m_info.sampleRate = static_cast<uint32_t>(m_sound.codec->sample_rate);
        }
        const AVStream* const video = m_format->streams[m_video.index]; // the format itself doesn't know its length
        if (video->duration != AV_NOPTS_VALUE)
            m_info.duration = static_cast<uint32_t>(av_rescale_q(video->duration, video->time_base, {1, 1000}));
        return true;
    }

    const MovieInfo& Info() const override
    {
        return m_info;
    }

    MovieData Read(MovieFrame* frame, MovieSound* sound) override
    {
        for (;;)
        {
            const bool hasSound = m_sound.codec && !m_sound.isAtEnd;
            if (!hasSound && m_video.isAtEnd)
                return MovieData::End;
            const bool isSound = hasSound && (m_video.isAtEnd || m_sound.next <= m_video.next);
            Stream* const stream = isSound ? &m_sound : &m_video;
            if (avcodec_receive_frame(stream->codec.get(), m_frame.get()) < 0)
                Feed(stream);
            else if (isSound ? CopySound(sound) : CopyFrame(frame))
                return isSound ? MovieData::Sound : MovieData::Video;
        }
    }

    bool Rewind() override
    {
        if (av_seek_frame(m_format.get(), m_video.index, 0, AVSEEK_FLAG_BACKWARD) < 0)
            return false;
        for (Stream* const stream : {&m_video, &m_sound})
        {
            if (stream->codec)
                avcodec_flush_buffers(stream->codec.get());
            stream->packets.clear();
            stream->next = 0;
            stream->isDraining = false;
            stream->isAtEnd = false;
        }
        return true;
    }

private:
    using Packet = std::unique_ptr<AVPacket, FreePacket>;
    struct Stream
    {
        int index = -1;
        std::unique_ptr<AVCodecContext, FreeCodec> codec;
        std::deque<Packet> packets; // read while looking for the other stream's
        int64_t next = 0;           // when the next frame starts if it doesn't say so
        bool isDraining = false;    // the decoder was told that there's no more
        bool isAtEnd = false;       // and has given all it had
    };

    bool OpenStream(AVMediaType type, Stream* stream)
    {
        const AVCodec* codec = nullptr;
        const int index = av_find_best_stream(m_format.get(), type, -1, -1, &codec, 0);
        if (index < 0 || !codec)
            return false;
        stream->codec.reset(avcodec_alloc_context3(codec));
        if (!stream->codec ||
            avcodec_parameters_to_context(stream->codec.get(), m_format->streams[index]->codecpar) < 0 ||
            avcodec_open2(stream->codec.get(), codec, nullptr) < 0)
        {
            stream->codec.reset();
            return false;
        }
        stream->index = index;
        return true;
    }

    bool ReadVideoInfo()
    {
        const int width = m_video.codec->width;
        const int height = m_video.codec->height;
        if (width <= 0 || height <= 0 || (width & 1) || (height & 1))
            return false;
        m_info.width = static_cast<uint32_t>(width);
        m_info.height = static_cast<uint32_t>(height);
        const AVRational rate = av_guess_frame_rate(m_format.get(), m_format->streams[m_video.index], nullptr);
        m_info.frameRate = rate.num > 0 && rate.den > 0 ? static_cast<float>(av_q2d(rate)) : kUsualFrameRate;
        return true;
    }

    // Gives the stream's decoder its next packet, keeping the other stream's that come before it in the file.
    // At the end the decoder is told to give what it still has.
    void Feed(Stream* stream)
    {
        if (stream->isDraining)
        {
            stream->isAtEnd = true;
            return;
        }
        while (stream->packets.empty())
        {
            Packet packet(av_packet_alloc());
            if (!packet || av_read_frame(m_format.get(), packet.get()) < 0)
            {
                avcodec_send_packet(stream->codec.get(), nullptr);
                stream->isDraining = true;
                return;
            }
            for (Stream* const each : {&m_video, &m_sound})
            {
                if (each->codec && each->index == packet->stream_index)
                {
                    each->packets.push_back(std::move(packet));
                    break;
                }
            }
        }
        avcodec_send_packet(stream->codec.get(), stream->packets.front().get());
        stream->packets.pop_front();
    }

    int64_t TimeOf(const Stream& stream) const
    {
        const int64_t time = m_frame->best_effort_timestamp;
        return time == AV_NOPTS_VALUE ? stream.next
                                      : av_rescale_q(time, m_format->streams[stream.index]->time_base, kTicks);
    }

    // The size can't change once the movie is open, as the frames are taken to have the first one.
    bool CopyFrame(MovieFrame* frame)
    {
        const int width = static_cast<int>(m_info.width);
        const int height = static_cast<int>(m_info.height);
        if (m_frame->width != width || m_frame->height != height ||
            (m_frame->format != AV_PIX_FMT_YUV420P && m_frame->format != AV_PIX_FMT_YUVJ420P))
            return false;
        frame->pixels.resize(size_t{m_info.width} * m_info.height * 3 / 2);
        const int size = av_image_copy_to_buffer(frame->pixels.data(), static_cast<int>(frame->pixels.size()),
                                                 m_frame->data, m_frame->linesize, AV_PIX_FMT_YUV420P, width, height, 1);
        frame->time = TimeOf(m_video);
        m_video.next = frame->time + static_cast<int64_t>(static_cast<float>(kTicksPerSecond) / m_info.frameRate);
        return size > 0;
    }

    bool CopySound(MovieSound* sound)
    {
        constexpr float kLoudest = 32768.0f;
        const auto channels = static_cast<int>(m_info.channels);
        const int count = m_frame->nb_samples;
        if (m_frame->format != AV_SAMPLE_FMT_FLTP || m_frame->ch_layout.nb_channels != channels || count <= 0)
            return false;
        sound->samples.resize(static_cast<size_t>(count) * static_cast<size_t>(channels));
        for (int channel = 0; channel < channels; ++channel)
        {
            const auto* const from = reinterpret_cast<const float*>(m_frame->extended_data[channel]);
            for (int i = 0; i < count; ++i)
            {
                const float value = std::clamp(from[i] * kLoudest, -kLoudest, kLoudest - 1.0f);
                sound->samples[static_cast<size_t>(i * channels + channel)] = static_cast<int16_t>(std::lrint(value));
            }
        }
        sound->time = TimeOf(m_sound);
        m_sound.next = sound->time + count * kTicksPerSecond / static_cast<int64_t>(m_info.sampleRate);
        return true;
    }

    // In this order, so that what's read from goes last.
    Memory m_memory;
    std::unique_ptr<AVIOContext, FreeReader> m_reader;
    std::unique_ptr<AVFormatContext, CloseFormat> m_format;
    Stream m_video;
    Stream m_sound;
    std::unique_ptr<AVFrame, FreeFrame> m_frame;
    MovieInfo m_info = {};
};
} // namespace

std::unique_ptr<WmvDecoder> OpenWmv(const MovieSource& source)
{
    auto decoder = std::make_unique<Decoder>();
    if (!decoder->Open(source))
        return nullptr;
    return decoder;
}
} // namespace video
