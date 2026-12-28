#include "assets/read_ahead.h"

#include <algorithm>
#include <condition_variable>
#include <fstream>
#include <future>
#include <memory>
#include <mutex>
#include <optional>
#include <thread>
#include <utility>

#include "assets/pack.h"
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

struct Pack
{
    size_t first, end; // of the pieces, which those of all packs are in one row of
    PackUse use;
    bool isWanted = false; // else only the pieces that are waited for are read
    uint64_t lastAsked = 0; // a later one is higher
};

class ReadAhead
{
public:
    void Start(std::vector<std::filesystem::path> movies, const PackTable& table)
    {
        std::lock_guard guard(lock);
        size_t count = 0;
        for (const PackFile& file : table.Files())
        {
            const size_t end = count + (file.bytes + kPiece - 1) / kPiece;
            packs.push_back({count, end, file.use});
            count = end;
        }
        if (!count)
            return;
        pieces.resize(count);
        // Half of what's free: with less memory the last pieces would only push out the first.
        mostRead = static_cast<size_t>(platform::FreeMemory() / 2 / kPiece);
        const bool keepsAll = table.KeepsAll() && count <= mostRead;
        for (Pack& pack : packs)
            pack.isWanted = keepsAll || pack.use == PackUse::AtStart;
        std::thread([this, movies = std::move(movies), &table] { Work(movies, table); }).detach();
    }

    void WhenRead(size_t file, uint64_t at, uint64_t bytes, std::function<void()> done)
    {
        {
            std::lock_guard guard(lock);
            std::shared_ptr<Waiter> waiter;
            if (file < packs.size() && !pieces.empty())
            {
                Pack& pack = packs[file];
                pack.lastAsked = ++asked;
                const auto after = static_cast<size_t>((at + bytes + kPiece - 1) / kPiece);
                const size_t end = std::min(pack.end, pack.first + after);
                for (size_t i = pack.first + static_cast<size_t>(at / kPiece); i < end; ++i)
                {
                    if (pieces[i].isRead)
                        continue;
                    if (!waiter)
                        waiter = std::make_shared<Waiter>(std::move(done), 0);
                    ++waiter->left;
                    pieces[i].waiters.push_back(waiter);
                }
                if (waiter)
                    pack.isWanted |= pack.use != PackUse::InParts;
            }
            if (waiter)
            {
                wake.notify_one();
                return;
            }
        }
        done();
    }

private:
    void Work(const std::vector<std::filesystem::path>& movies, const PackTable& table)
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
        std::vector<std::ifstream> streams(packs.size());
        for (;;)
        {
            const size_t piece = Next();
            const size_t file = FileOf(piece);
            std::ifstream& stream = streams[file];
            // Without the pack, whoever waits finds that out for themselves.
            if (stream.is_open() || table.Open(file, &stream))
            {
                stream.clear();
                stream.seekg(static_cast<std::streamoff>((piece - packs[file].first) * kPiece));
                stream.read(buffer.data(), static_cast<std::streamsize>(buffer.size()));
            }
            Finish(piece);
        }
    }

    size_t FileOf(size_t piece) const
    {
        size_t file = 0;
        while (piece >= packs[file].end)
            ++file;
        return file;
    }

    // Sleeps until there's one to read.
    size_t Next()
    {
        std::unique_lock guard(lock);
        for (;;)
        {
            if (const std::optional<size_t> piece = Pick())
                return *piece;
            wake.wait(guard);
        }
    }

    // The next one that's waited for, or what comes before it when that's little.
    std::optional<size_t> Pick()
    {
        std::optional<size_t> piece;
        for (size_t skipped = 0; skipped < pieces.size(); ++skipped)
        {
            const size_t at = (next + skipped) % pieces.size();
            const bool isWaitedFor = !pieces[at].waiters.empty();
            if (!isWaitedFor && (pieces[at].isRead || piece || !packs[FileOf(at)].isWanted))
                continue;
            if (!piece || at - *piece > kNear) // one before it wraps to a high number
                piece = at;
            if (isWaitedFor)
                break;
        }
        if (!piece)
            return {};
        Pack& pack = packs[FileOf(*piece)];
        if (readCount >= mostRead && !Forget(pack) && pieces[*piece].waiters.empty())
        {
            pack.isWanted = false; // there's no room for the rest of it
            return Pick();
        }
        next = (*piece + 1) % pieces.size();
        return piece;
    }

    // Leaves the memory of the pack that was asked for the longest ago to the system. It's read again if it's needed.
    bool Forget(const Pack& forPack)
    {
        Pack* oldest = nullptr;
        for (Pack& pack : packs)
        {
            const bool hasRead = std::any_of(pieces.begin() + static_cast<std::ptrdiff_t>(pack.first),
                                             pieces.begin() + static_cast<std::ptrdiff_t>(pack.end),
                                             [](const Piece& piece) { return piece.isRead; });
            if (hasRead && pack.lastAsked < forPack.lastAsked && (!oldest || pack.lastAsked < oldest->lastAsked))
                oldest = &pack;
        }
        if (!oldest)
            return false;
        oldest->isWanted = false;
        for (size_t i = oldest->first; i < oldest->end; ++i)
            readCount -= std::exchange(pieces[i].isRead, false) ? 1 : 0;
        return true;
    }

    void Finish(size_t piece)
    {
        std::vector<std::shared_ptr<Waiter>> finished;
        {
            std::lock_guard guard(lock);
            pieces[piece].isRead = true;
            ++readCount;
            finished = std::exchange(pieces[piece].waiters, {});
            std::erase_if(finished, [](const std::shared_ptr<Waiter>& waiter) { return --waiter->left != 0; });
        }
        for (const std::shared_ptr<Waiter>& waiter : finished)
            waiter->done();
    }

    std::mutex lock; // of all but where each pack's pieces are, which stays as it was at the start
    std::condition_variable wake;
    std::vector<Pack> packs;
    std::vector<Piece> pieces;
    size_t next = 0;
    size_t readCount = 0, mostRead = 0;
    uint64_t asked = 0;
};

// Never destroyed: the thread may still be reading when the process ends.
ReadAhead& TheReadAhead()
{
    static ReadAhead& readAhead = *new ReadAhead;
    return readAhead;
}
} // namespace

void ReadAhead_Start(std::vector<std::filesystem::path> movies, const PackTable& packs)
{
    TheReadAhead().Start(std::move(movies), packs);
}

void ReadAhead_WhenRead(size_t file, uint64_t at, uint64_t bytes, std::function<void()> done)
{
    TheReadAhead().WhenRead(file, at, bytes, std::move(done));
}

void ReadAhead_WaitFor(size_t file, uint64_t at, uint64_t bytes)
{
    std::promise<void> isRead;
    ReadAhead_WhenRead(file, at, bytes, [&] { isRead.set_value(); });
    isRead.get_future().wait();
}
} // namespace assets
