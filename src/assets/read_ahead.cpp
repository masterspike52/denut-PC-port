#include "assets/read_ahead.h"

#include <algorithm>
#include <fstream>
#include <future>
#include <memory>
#include <mutex>
#include <system_error>
#include <thread>
#include <utility>

#include "platform/platform.h"

namespace assets
{
namespace
{
constexpr size_t kPiece = 0x100000;
constexpr size_t kNear = 2; // pieces that a hard disk reads as fast as it skips them

struct Waiter
{
    std::function<void()> done;
    size_t left; // pieces to be read
};

struct Piece
{
    bool isRead = false;
    std::vector<std::shared_ptr<Waiter>> waiters;
};

class ReadAhead
{
public:
    void Start(std::vector<std::filesystem::path> movies, const std::filesystem::path& pack)
    {
        std::error_code error;
        const uint64_t size = std::filesystem::file_size(pack, error);
        if (error || !size)
            return;
        std::lock_guard guard(lock);
        pieces.resize(static_cast<size_t>((size + kPiece - 1) / kPiece));
        isReading = true;
        std::thread([this, movies = std::move(movies), pack] { Work(movies, pack); }).detach();
    }

    void WhenRead(uint64_t at, uint64_t bytes, std::function<void()> done)
    {
        {
            std::lock_guard guard(lock);
            std::shared_ptr<Waiter> waiter;
            const auto end = std::min(pieces.size(), static_cast<size_t>((at + bytes + kPiece - 1) / kPiece));
            for (auto i = static_cast<size_t>(at / kPiece); isReading && i < end; ++i)
            {
                if (pieces[i].isRead)
                    continue;
                if (!waiter)
                    waiter = std::make_shared<Waiter>(std::move(done), 0);
                ++waiter->left;
                pieces[i].waiters.push_back(waiter);
            }
            if (waiter)
                return;
        }
        done();
    }

private:
    void Work(const std::vector<std::filesystem::path>& movies, const std::filesystem::path& pack)
    {
        platform::SetCurrentThreadPriority(platform::kGamePriority);
        std::vector<char> buffer(kPiece);
        for (const std::filesystem::path& movie : movies)
        {
            std::ifstream stream(movie, std::ios::binary);
            while (stream.read(buffer.data(), static_cast<std::streamsize>(buffer.size())))
            {
            }
        }
        std::ifstream stream(pack, std::ios::binary);
        // Half of what's free: with less memory the last pieces would only push out the first.
        const uint64_t most = platform::FreeMemory() / 2 / kPiece;
        for (size_t left = static_cast<size_t>(std::min<uint64_t>(pieces.size(), most)); left && stream; --left)
        {
            const size_t piece = Next();
            stream.seekg(static_cast<std::streamoff>(piece * kPiece));
            stream.read(buffer.data(), static_cast<std::streamsize>(buffer.size()));
            if (stream.eof())
                stream.clear(); // the last piece is shorter
            Finish(piece);
        }
        End();
    }

    // The next one that's waited for, or what comes before it when that's little.
    size_t Next()
    {
        std::lock_guard guard(lock);
        while (pieces[next].isRead)
            next = (next + 1) % pieces.size();
        for (size_t skipped = 0; skipped < pieces.size(); ++skipped)
        {
            const size_t piece = (next + skipped) % pieces.size();
            if (pieces[piece].waiters.empty())
                continue;
            if (skipped > kNear)
                next = piece;
            break;
        }
        const size_t piece = next;
        next = (next + 1) % pieces.size();
        return piece;
    }

    void Finish(size_t piece)
    {
        std::vector<std::shared_ptr<Waiter>> finished;
        {
            std::lock_guard guard(lock);
            pieces[piece].isRead = true;
            finished = std::exchange(pieces[piece].waiters, {});
            std::erase_if(finished, [](const std::shared_ptr<Waiter>& waiter) { return --waiter->left != 0; });
        }
        for (const std::shared_ptr<Waiter>& waiter : finished)
            waiter->done();
    }

    // Whoever still waits then reads from the disk itself.
    void End()
    {
        {
            std::lock_guard guard(lock);
            isReading = false;
        }
        for (size_t piece = 0; piece < pieces.size(); ++piece)
            Finish(piece);
    }

    std::mutex lock;
    std::vector<Piece> pieces;
    size_t next = 0;
    bool isReading = false;
};

// Never destroyed: the thread may still be reading when the process ends.
ReadAhead& TheReadAhead()
{
    static ReadAhead& readAhead = *new ReadAhead;
    return readAhead;
}
} // namespace

void ReadAhead_Start(std::vector<std::filesystem::path> movies, const std::filesystem::path& pack)
{
    TheReadAhead().Start(std::move(movies), pack);
}

void ReadAhead_WhenRead(uint64_t at, uint64_t bytes, std::function<void()> done)
{
    TheReadAhead().WhenRead(at, bytes, std::move(done));
}

void ReadAhead_WaitFor(uint64_t at, uint64_t bytes)
{
    std::promise<void> isRead;
    ReadAhead_WhenRead(at, bytes, [&] { isRead.set_value(); });
    isRead.get_future().wait();
}
} // namespace assets
