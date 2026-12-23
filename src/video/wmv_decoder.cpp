#include "video/wmv_decoder.h"

#include <windows.h>

#include <objbase.h>

#include <cguid.h>
#include <propidl.h>

#include <mfapi.h>
#include <mferror.h>
#include <mfidl.h>
#include <mfreadwrite.h>
#include <shlwapi.h>
#include <wrl/client.h>

#include <algorithm>
#include <cstring>

using Microsoft::WRL::ComPtr;

namespace video
{
namespace
{
constexpr DWORD kNoStream = 0xFFFFFFFF;
constexpr DWORD kMostStreams = 127; // that an ASF file can have
constexpr DWORD kAllStreams = static_cast<DWORD>(MF_SOURCE_READER_ALL_STREAMS);
constexpr DWORD kAnyStream = static_cast<DWORD>(MF_SOURCE_READER_ANY_STREAM);
constexpr DWORD kWholeSource = static_cast<DWORD>(MF_SOURCE_READER_MEDIASOURCE);
constexpr float kUsualFrameRate = 30.0f;

struct ComThread
{
    HRESULT result = CoInitializeEx(nullptr, COINIT_MULTITHREADED);
    ~ComThread()
    {
        if (SUCCEEDED(result))
            CoUninitialize();
    }
};

struct MediaFoundation
{
    HRESULT result = MFStartup(MF_VERSION, MFSTARTUP_LITE);
    ~MediaFoundation()
    {
        if (SUCCEEDED(result))
            MFShutdown();
    }
};

HRESULT OpenBytes(const MovieSource& source, IMFByteStream** bytes)
{
    if (source.data)
    {
        ComPtr<IStream> memory;
        memory.Attach(SHCreateMemStream(static_cast<const BYTE*>(source.data), source.size));
        return memory ? MFCreateMFByteStreamOnStream(memory.Get(), bytes) : E_OUTOFMEMORY;
    }
    const int length = MultiByteToWideChar(CP_ACP, 0, source.path.c_str(), -1, nullptr, 0);
    if (length <= 0)
        return E_INVALIDARG;
    std::wstring path(static_cast<size_t>(length), L'\0');
    MultiByteToWideChar(CP_ACP, 0, source.path.c_str(), -1, path.data(), length);
    return MFCreateFile(MF_ACCESSMODE_READ, MF_OPENMODE_FAIL_IF_NOT_EXIST, MF_FILEFLAGS_NONE, path.c_str(), bytes);
}

class Decoder final : public WmvDecoder
{
public:
    bool Open(const MovieSource& source)
    {
        if (FAILED(m_media.result))
            return false;
        ComPtr<IMFByteStream> bytes;
        if (FAILED(OpenBytes(source, &bytes)))
            return false;
        ComPtr<IMFAttributes> attributes;
        if (SUCCEEDED(bytes.As(&attributes)))
            attributes->SetString(MF_BYTESTREAM_CONTENT_TYPE, L"video/x-ms-wmv");
        if (FAILED(MFCreateSourceReaderFromByteStream(bytes.Get(), nullptr, &m_reader)))
            return false;

        m_reader->SetStreamSelection(kAllStreams, FALSE);
        FindStreams();
        if (m_video == kNoStream || !SelectVideo())
            return false;
        if (m_sound != kNoStream && !SelectSound())
        {
            m_reader->SetStreamSelection(m_sound, FALSE);
            m_sound = kNoStream;
            m_info.channels = 0;
            m_info.sampleRate = 0;
        }

        PROPVARIANT duration;
        PropVariantInit(&duration);
        if (SUCCEEDED(m_reader->GetPresentationAttribute(kWholeSource, MF_PD_DURATION, &duration)) &&
            duration.vt == VT_UI8)
            m_info.duration = static_cast<uint32_t>(duration.uhVal.QuadPart / (kTicksPerSecond / 1000));
        PropVariantClear(&duration);
        ResetEnds();
        return true;
    }

    const MovieInfo& Info() const override
    {
        return m_info;
    }

    MovieData Read(MovieFrame* frame, MovieSound* sound) override
    {
        while (!m_videoEnded || !m_soundEnded)
        {
            DWORD stream = 0;
            DWORD flags = 0;
            LONGLONG time = 0;
            ComPtr<IMFSample> sample;
            if (FAILED(m_reader->ReadSample(kAnyStream, 0, &stream, &flags, &time, &sample)) ||
                (flags & MF_SOURCE_READERF_ERROR))
                break;
            if ((flags & MF_SOURCE_READERF_CURRENTMEDIATYPECHANGED) && stream == m_video && !ReadVideoType())
                break;
            if (flags & MF_SOURCE_READERF_ENDOFSTREAM)
            {
                m_videoEnded = m_videoEnded || stream == m_video;
                m_soundEnded = m_soundEnded || stream == m_sound;
            }
            if (!sample)
                continue;
            if (stream == m_video && CopyFrame(sample.Get(), &frame->pixels))
            {
                frame->time = time;
                return MovieData::Video;
            }
            if (stream == m_sound && CopySound(sample.Get(), &sound->samples))
            {
                sound->time = time;
                return MovieData::Sound;
            }
        }
        return MovieData::End;
    }

    bool Rewind() override
    {
        PROPVARIANT start;
        PropVariantInit(&start);
        start.vt = VT_I8;
        start.hVal.QuadPart = 0;
        ResetEnds();
        return SUCCEEDED(m_reader->SetCurrentPosition(GUID_NULL, start));
    }

private:
    void ResetEnds()
    {
        m_videoEnded = false;
        m_soundEnded = m_sound == kNoStream;
    }

    void FindStreams()
    {
        for (DWORD stream = 0; stream < kMostStreams; ++stream)
        {
            ComPtr<IMFMediaType> type;
            const HRESULT result = m_reader->GetNativeMediaType(stream, 0, &type);
            if (result == MF_E_INVALIDSTREAMNUMBER)
                return;
            GUID major = {};
            if (FAILED(result) || FAILED(type->GetMajorType(&major)))
                continue;
            if (major == MFMediaType_Video && m_video == kNoStream)
                m_video = stream;
            else if (major == MFMediaType_Audio && m_sound == kNoStream)
                m_sound = stream;
        }
    }

    bool Select(DWORD stream, const GUID& major, const GUID& subtype)
    {
        ComPtr<IMFMediaType> type;
        return SUCCEEDED(MFCreateMediaType(&type)) && SUCCEEDED(type->SetGUID(MF_MT_MAJOR_TYPE, major)) &&
               SUCCEEDED(type->SetGUID(MF_MT_SUBTYPE, subtype)) &&
               SUCCEEDED(m_reader->SetCurrentMediaType(stream, nullptr, type.Get())) &&
               SUCCEEDED(m_reader->SetStreamSelection(stream, TRUE));
    }

    bool SelectVideo()
    {
        return Select(m_video, MFMediaType_Video, MFVideoFormat_NV12) && ReadVideoType();
    }

    // The size can't change once the movie is open, as the frames are taken to have the first one.
    bool ReadVideoType()
    {
        ComPtr<IMFMediaType> type;
        UINT32 width = 0;
        UINT32 height = 0;
        if (FAILED(m_reader->GetCurrentMediaType(m_video, &type)) ||
            FAILED(MFGetAttributeSize(type.Get(), MF_MT_FRAME_SIZE, &width, &height)))
            return false;
        if (!width || !height || (width & 1) || (height & 1))
            return false;
        if (m_info.width && (m_info.width != width || m_info.height != height))
            return false;
        m_info.width = width;
        m_info.height = height;
        m_stride = static_cast<LONG>(MFGetAttributeUINT32(type.Get(), MF_MT_DEFAULT_STRIDE, width));
        UINT32 frames = 0;
        UINT32 seconds = 0;
        const bool known =
            SUCCEEDED(MFGetAttributeRatio(type.Get(), MF_MT_FRAME_RATE, &frames, &seconds)) && frames && seconds;
        m_info.frameRate = known ? static_cast<float>(frames) / static_cast<float>(seconds) : kUsualFrameRate;
        return true;
    }

    bool SelectSound()
    {
        ComPtr<IMFMediaType> type;
        if (!Select(m_sound, MFMediaType_Audio, MFAudioFormat_PCM) ||
            FAILED(m_reader->GetCurrentMediaType(m_sound, &type)))
            return false;
        m_info.channels = MFGetAttributeUINT32(type.Get(), MF_MT_AUDIO_NUM_CHANNELS, 0);
        m_info.sampleRate = MFGetAttributeUINT32(type.Get(), MF_MT_AUDIO_SAMPLES_PER_SECOND, 0);
        const uint32_t bits = MFGetAttributeUINT32(type.Get(), MF_MT_AUDIO_BITS_PER_SAMPLE, 0);
        m_sampleBytes = bits / 8;
        return m_info.channels && m_info.sampleRate && (bits == 16 || bits == 24 || bits == 32);
    }

    // From NV12, whose second half has U and V in turn.
    void CopyPlanes(const BYTE* source, ptrdiff_t pitch, std::vector<uint8_t>* pixels) const
    {
        const size_t width = m_info.width;
        const size_t height = m_info.height;
        pixels->resize(width * height * 3 / 2);
        uint8_t* out = pixels->data();
        for (size_t y = 0; y < height; ++y, source += pitch, out += width)
            std::memcpy(out, source, width);
        uint8_t* u = out;
        uint8_t* v = out + width * height / 4;
        for (size_t y = 0; y < height / 2; ++y, source += pitch)
        {
            for (size_t x = 0; x < width; x += 2)
            {
                *u++ = source[x];
                *v++ = source[x + 1];
            }
        }
    }

    bool CopyFrame(IMFSample* sample, std::vector<uint8_t>* pixels) const
    {
        ComPtr<IMFMediaBuffer> buffer;
        if (FAILED(sample->ConvertToContiguousBuffer(&buffer)))
            return false;
        BYTE* data = nullptr;
        ComPtr<IMF2DBuffer> surface;
        LONG pitch = 0;
        if (SUCCEEDED(buffer.As(&surface)) && SUCCEEDED(surface->Lock2D(&data, &pitch)))
        {
            CopyPlanes(data, pitch, pixels);
            surface->Unlock2D();
            return true;
        }
        DWORD size = 0;
        if (FAILED(buffer->Lock(&data, nullptr, &size)))
            return false;
        const bool whole = m_stride >= static_cast<LONG>(m_info.width) &&
                           size >= static_cast<size_t>(m_stride) * m_info.height * 3 / 2;
        if (whole)
            CopyPlanes(data, m_stride, pixels);
        buffer->Unlock();
        return whole;
    }

    // Some movies have 24-bit sound; of a wider sample only the top 16 bits are kept.
    bool CopySound(IMFSample* sample, std::vector<int16_t>* samples) const
    {
        ComPtr<IMFMediaBuffer> buffer;
        BYTE* data = nullptr;
        DWORD size = 0;
        if (FAILED(sample->ConvertToContiguousBuffer(&buffer)) || FAILED(buffer->Lock(&data, nullptr, &size)))
            return false;
        const size_t frames = size / (static_cast<size_t>(m_sampleBytes) * m_info.channels);
        samples->resize(frames * m_info.channels);
        const BYTE* top = data + m_sampleBytes - sizeof(int16_t);
        for (int16_t& value : *samples)
        {
            std::memcpy(&value, top, sizeof(value));
            top += m_sampleBytes;
        }
        buffer->Unlock();
        return frames != 0;
    }

    // In this order, so that the reader goes first and COM last.
    ComThread m_com;
    MediaFoundation m_media;
    ComPtr<IMFSourceReader> m_reader;

    MovieInfo m_info = {};
    DWORD m_video = kNoStream;
    DWORD m_sound = kNoStream;
    LONG m_stride = 0;
    uint32_t m_sampleBytes = sizeof(int16_t);
    bool m_videoEnded = false;
    bool m_soundEnded = false;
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
