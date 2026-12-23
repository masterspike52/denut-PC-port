#include "assets/wave_bank.h"

#include <algorithm>
#include <condition_variable>
#include <cstring>
#include <deque>
#include <fstream>
#include <limits>
#include <mutex>
#include <string_view>
#include <system_error>
#include <thread>
#include <unordered_map>

#include "assets/content.h"
#include "assets/json.h"
#include "platform/platform.h"

namespace assets
{
namespace
{
constexpr uint32_t kReadPiece = 0x100000; // what one read gets before the next has its turn
constexpr uint64_t kStreamedBank = 1;     // the bit of the Xbox's bank flags

struct ReadJob
{
    const WaveBankFile* file;
    uint32_t offset;
    uint32_t left;
    uint8_t* out;
    WaveBankFile::ReadDone done;
};

// Never destroyed: the thread runs until the process ends.
struct Reads
{
    std::mutex lock;
    std::condition_variable wake; // a job was queued
    std::condition_variable idle; // the thread is through with a piece, or a done call
    std::deque<ReadJob> queue;
    const WaveBankFile* current = nullptr;
    uint32_t cancels = 0; // the CancelReads calls under way, which the thread stands aside for
    std::thread::id thread;
    bool started = false;
};

Reads& TheReads()
{
    static Reads& reads = *new Reads;
    return reads;
}

void ReadLoop()
{
    Reads& reads = TheReads();
    std::unique_lock guard(reads.lock);
    reads.thread = std::this_thread::get_id();
    for (;;)
    {
        reads.wake.wait(guard, [&] { return !reads.queue.empty() && !reads.cancels; });
        ReadJob job = std::move(reads.queue.front());
        reads.queue.pop_front();
        reads.current = job.file;
        guard.unlock();

        const uint32_t count = std::min(job.left, kReadPiece);
        const bool succeeded = job.file->Read(job.offset, count, job.out);
        job.offset += count;
        job.out += count;
        job.left -= count;
        const bool finished = !succeeded || !job.left;
        if (finished)
            job.done(succeeded);

        guard.lock();
        if (!finished)
            reads.queue.push_back(std::move(job));
        reads.current = nullptr;
        reads.idle.notify_all();
    }
}

bool GetMember(const Json& object, std::string_view name, uint32_t* out)
{
    const Json* const member = object.Find(name);
    uint64_t value = 0;
    if (!member || !member->GetUnsigned(&value) || value > std::numeric_limits<uint32_t>::max())
        return false;
    *out = static_cast<uint32_t>(value);
    return true;
}

bool ReadRow(const Json& wave, WaveBankRow* row)
{
    return GetMember(wave, "rate", &row->rate) && GetMember(wave, "samples", &row->samples) &&
           GetMember(wave, "loopStart", &row->loopStart) && GetMember(wave, "loopSamples", &row->loopSamples) &&
           GetMember(wave, "channels", &row->channels);
}

uint64_t AlignUp(uint64_t value)
{
    return (value + kWaveBankAlignment - 1) & ~uint64_t{kWaveBankAlignment - 1};
}
} // namespace

bool WaveBankFile::Open(uint32_t id)
{
    std::vector<uint8_t> text;
    Json bank;
    std::string why;
    if (!Content_ReadFile(id, &text) ||
        !Json::Parse({reinterpret_cast<const char*>(text.data()), text.size()}, &bank, &why))
        return false;
    const Json* const name = bank.Find("name");
    const Json* const waves = bank.Find("waves");
    uint32_t bankFlags = 0;
    if (!name || !waves || !GetMember(bank, "flags", &bankFlags))
        return false;

    folder = platform::HostPath(Content_GamePath(id).c_str());
    folder.replace_extension();
    std::unordered_map<std::string, uint64_t> sizes;
    std::error_code error;
    for (std::filesystem::directory_iterator it(folder, error), end; !error && it != end; it.increment(error))
    {
        std::error_code sizeError;
        const uint64_t bytes = it->file_size(sizeError);
        if (!sizeError)
            sizes.emplace(it->path().filename().string(), bytes);
    }

    const auto waveCount = static_cast<uint32_t>(waves->Count());
    WaveBankHeader header = {};
    header.magic = kWaveBankMagic;
    header.size = static_cast<uint32_t>(sizeof(WaveBankHeader) + sizeof(WaveBankRow) * waveCount);
    header.waveCount = waveCount;
    header.streamed = (bankFlags & kStreamedBank) != 0;
    std::memcpy(header.name, name->Text().data(), std::min(name->Text().size(), sizeof(header.name) - 1));

    head.assign(header.size, 0);
    parts.clear();
    std::memcpy(head.data(), &header, sizeof(header));
    uint64_t at = AlignUp(header.size);
    for (uint32_t i = 0; i < waveCount; ++i)
    {
        const Json& wave = waves->At(i);
        const Json* const file = wave.Find("file");
        WaveBankRow row = {};
        if (!file || !ReadRow(wave, &row))
            return false;
        const auto found = sizes.find(file->Text());
        const uint64_t bytes = found != sizes.end() ? found->second : 0;
        if (at + bytes > std::numeric_limits<uint32_t>::max() - kWaveBankAlignment)
            return false;
        row.offset = static_cast<uint32_t>(at);
        row.size = static_cast<uint32_t>(bytes);
        std::memcpy(head.data() + sizeof(WaveBankHeader) + sizeof(WaveBankRow) * i, &row, sizeof(row));
        if (bytes)
            parts.push_back({file->Text(), row.offset, row.size});
        at = AlignUp(at + bytes);
    }
    size = static_cast<uint32_t>(at);
    return true;
}

bool WaveBankFile::Read(uint32_t offset, uint32_t count, uint8_t* out) const
{
    if (offset > size || count > size - offset)
        return false;
    std::memset(out, 0, count); // the gaps between the files
    const uint32_t end = offset + count;
    if (offset < head.size())
        std::memcpy(out, head.data() + offset, std::min<size_t>(count, head.size() - offset));

    auto part = std::partition_point(parts.begin(), parts.end(),
                                     [offset](const Part& p) { return p.offset + p.size <= offset; });
    for (; part != parts.end() && part->offset < end; ++part)
    {
        const uint32_t begin = std::max(offset, part->offset);
        const uint32_t bytes = std::min(end, part->offset + part->size) - begin;
        std::ifstream stream(folder / part->file, std::ios::binary);
        stream.seekg(begin - part->offset);
        stream.read(reinterpret_cast<char*>(out + (begin - offset)), bytes);
        if (!stream || stream.gcount() != static_cast<std::streamsize>(bytes))
            return false;
    }
    return true;
}

void WaveBankFile::ReadAsync(uint32_t offset, uint32_t count, uint8_t* out, ReadDone done)
{
    Reads& reads = TheReads();
    {
        std::lock_guard guard(reads.lock);
        reads.queue.push_back({this, offset, count, out, std::move(done)});
        if (!reads.started)
        {
            reads.started = true;
            std::thread(ReadLoop).detach();
        }
    }
    reads.wake.notify_one();
}

void WaveBankFile::CancelReads()
{
    Reads& reads = TheReads();
    std::vector<ReadJob> cancelled;
    {
        std::unique_lock guard(reads.lock);
        ++reads.cancels;
        if (reads.thread != std::this_thread::get_id()) // else this is inside a done call
            reads.idle.wait(guard, [&] { return reads.current != this; });
        --reads.cancels;
        for (auto it = reads.queue.begin(); it != reads.queue.end();)
        {
            if (it->file == this)
            {
                cancelled.push_back(std::move(*it));
                it = reads.queue.erase(it);
            }
            else
            {
                ++it;
            }
        }
    }
    reads.wake.notify_one();
    for (const ReadJob& job : cancelled)
        job.done(false);
}
} // namespace assets
