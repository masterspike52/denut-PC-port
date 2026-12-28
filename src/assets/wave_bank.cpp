#include "assets/wave_bank.h"

#include <algorithm>
#include <condition_variable>
#include <cstring>
#include <deque>
#include <mutex>
#include <thread>
#include <utility>
#include <vector>

#include "assets/content.h"
#include "assets/read_ahead.h"
#include "platform/platform.h"

namespace assets
{
namespace
{
constexpr uint32_t kReadPiece = 0x100000; // what one read gets before a streamed one can go ahead of it

struct ReadJob
{
    WaveBankFile* file;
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
        // As the Xbox had it, what is streamed goes before the banks that are read whole.
        auto next = std::find_if(reads.queue.begin(), reads.queue.end(),
                                 [](const ReadJob& waiting) { return waiting.file->IsStreamed(); });
        if (next == reads.queue.end())
            next = reads.queue.begin();
        ReadJob job = std::move(*next);
        reads.queue.erase(next);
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
            reads.queue.push_front(std::move(job));
        reads.current = nullptr;
        reads.idle.notify_all();
    }
}
} // namespace

bool WaveBankFile::Open(uint32_t id)
{
    folder = platform::HostPath(Content_GamePath(id).c_str());
    folder.replace_extension();
    if (OpenPacked(id))
        return true;
    restAt = 0;
    std::vector<uint8_t> json;
    return Content_ReadFile(id, &json) && layout.FromFiles(json, folder);
}

bool WaveBankFile::OpenPacked(uint32_t id)
{
    PackedPlace place;
    if (!Content_FindPacked(id, {}, &place))
        return false;
    ReadAhead_WaitFor(place.file, place.at, place.bytes);
    std::ifstream headPack;
    if (!Content_OpenPack(place.file, &headPack))
        return false;
    headPack.seekg(static_cast<std::streamoff>(place.at));
    std::vector<uint8_t> bytes(place.bytes);
    if (!headPack.read(reinterpret_cast<char*>(bytes.data()), place.bytes) || !layout.FromPack(bytes))
        return false;
    if (layout.isStreamed)
        return true;
    if (!Content_FindPacked(id, kPackedWaves, &place) || place.bytes != layout.size - layout.head.size() ||
        !Content_OpenPack(place.file, &pack))
        return false;
    packFile = place.file;
    restAt = place.at;
    return true;
}

bool WaveBankFile::Read(uint32_t offset, uint32_t count, uint8_t* out)
{
    if (!restAt)
        return layout.Read(folder, offset, count, out);
    if (offset > layout.size || count > layout.size - offset)
        return false;
    const auto headBytes = static_cast<uint32_t>(layout.head.size());
    const uint32_t ofHead = offset < headBytes ? std::min(count, headBytes - offset) : 0;
    if (ofHead)
        std::memcpy(out, layout.head.data() + offset, ofHead);
    if (ofHead == count)
        return true;
    const uint64_t at = restAt + offset + ofHead - headBytes;
    ReadAhead_WaitFor(packFile, at, count - ofHead);
    pack.clear();
    pack.seekg(static_cast<std::streamoff>(at));
    return bool(pack.read(reinterpret_cast<char*>(out + ofHead), count - ofHead));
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
