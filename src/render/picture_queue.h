#pragma once

#include <algorithm>
#include <atomic>
#include <cstdint>
#include <deque>
#include <functional>
#include <iterator>
#include <memory>
#include <mutex>
#include <optional>
#include <thread>
#include <utility>
#include <vector>

#include "platform/platform.h"
#include "platform/window.h"
#include "render/picture_rate.h"

// Gives the queue what's recorded and shows the frames. Until the next frame is whole, the commands of the last one from
// BeginPicture on are run again and again, each time with things further on their way from where they were before it.
namespace render
{
// What each backend's frames have; the rest of theirs is what it shows and what puts all back for the next time.
struct ShownFrame
{
    uint32_t syncInterval = 0;
    int64_t showAt = 0; // by platform::QueryCounter, or 0 for at once; until then what comes behind it goes on
};

// A step for the queue, with what it has of these. Lists are the backend's recorded commands.
template <typename Device>
struct QueueStep
{
    using List = typename Device::List;

    std::vector<List> ahead; // run before the lists, and only once
    std::vector<List> lists;
    std::vector<List> twins; // the same again, as a list can't be run while it still runs
    uint64_t value = 0;      // for the fence
    bool beginsPicture = false;
    int64_t time = 0;        // of what the picture shows, by platform::QueryCounter
    bool dropsLater = false; // the frames that wait to be shown
    std::optional<typename Device::Frame> frame;
};

// The device is what the backend's graphics API does for it, on this queue's thread alone. It has
//   the types List, Frame and Kept, a frame's image that's to be shown later;
//   Execute, which may hold a list back when more follow at once, and Signal, for the fence that the steps' values go to;
//   SignalPicture, DonePicture, WaitForPicture and SetEventAt, for a second fence that counts the pictures;
//   NoteDone, which is told how far that is before any list is run again;
//   BeginPicture, which sets how much of the way is left, after putting back all that the given frame's picture changed;
//   CopyToWindow, and Present, which says whether the display had no room for it;
//   MostKept, MakeKept and Keep, which returns the frame with the image that's to be shown instead of its own.
template <typename Device>
class PictureQueue
{
public:
    using List = typename Device::List;
    using Frame = typename Device::Frame;
    using Step = QueueStep<Device>;

    PictureQueue() = default;
    PictureQueue(const PictureQueue&) = delete;
    PictureQueue& operator=(const PictureQueue&) = delete;
    ~PictureQueue() { Stop(); }

    // The steps' values go to the fence. Those of a picture only do once it isn't shown any more, as it uses what they
    // keep. willShow is called on this queue's thread before each picture is shown.
    bool Start(Device& device, std::function<void()> willShow);
    void Stop(); // once the queue has everything

    void Add(Step step);
    void Hurry(uint64_t value); // someone waits for it, so nothing is held back up to there

    uint64_t ShownCount() const { return m_shownCount.load(std::memory_order_relaxed); }

private:
    enum Kind : uint32_t
    {
        kFirst, // the first time, with all that comes ahead of the picture
        kAgain,
        kOther, // a frame without a picture
        kKindCount,
    };

    struct Flight
    {
        uint64_t number;
        Kind kind;
        int64_t begun;
    };

    struct PictureStep
    {
        std::vector<List> lists[2];
    };

    // A frame to be shown later, in an image of its own.
    struct KeptFrame
    {
        std::unique_ptr<typename Device::Kept> image;
        Frame frame;
        uint64_t number = 0; // the picture after which the GPU is done with it
    };

    static constexpr size_t kPicturesAhead = 2; // that the GPU has, so that it never waits for the next
    static constexpr int64_t kLongestWaysPerSecond = 10; // from one picture to the next; nothing moves smoothly over it
    static constexpr int64_t kDelayTakenBack = 16;       // the part of what's too much of it, with each frame
    static constexpr int64_t kCostTaken = 8;             // the part of a new measurement

    void Work();
    void WaitForWork(uint64_t number); // or for the GPU to be done with that picture, unless it's 0
    bool IsEarly() const; // for another picture, as there may only be so many in a second
    std::optional<Step> Take();
    void Give(Step& step);
    void Release(); // what's held for a picture, which then can't be shown again
    void BeginPicture(int64_t time);
    bool ShowAgain();
    void Show(const Frame& frame, Kind kind);

    bool Keep(const Frame& frame); // false when there's no room
    bool ShowKept(bool isDue);     // the next one, when it's time or isDue is set
    void DropKept();
    void FreeSpare(); // what the GPU is done with

    int64_t KeptAt() const; // when the next one goes to the display

    void ExecuteApart(const std::vector<List>& lists);
    void Signal(uint64_t value);
    void SetLeft(const Frame* again, float left);

    void NoteFinished();
    int64_t NextAt(Kind kind) const; // when a picture would be done
    float LeftAt(int64_t at) const;

    Device* m_device = nullptr;
    std::function<void()> m_willShow;
    platform::Event* m_event = nullptr;     // there may be something to do
    platform::WaitTimer* m_timer = nullptr; // for m_nextAt
    std::thread m_thread;
    std::atomic<uint64_t> m_hurried{0};
    std::atomic<uint64_t> m_shownCount{0};
    std::atomic<bool> m_ends{false};

    std::mutex m_mutex; // for the next two
    std::deque<Step> m_steps;
    std::deque<int64_t> m_wholeAt; // since when each of the whole frames in m_steps has been there

    // The thread's.
    uint64_t m_number = 0;      // of the last picture
    std::deque<Flight> m_flights; // that the GPU hasn't finished
    int64_t m_costs[kKindCount];
    int64_t m_finishedAt = 0;
    int64_t m_expected = 0; // when the last of them will be done
    int64_t m_nextAt = 0;   // no picture is begun before then

    std::deque<std::unique_ptr<KeptFrame>> m_kept; // by when they're to be shown
    std::vector<std::unique_ptr<KeptFrame>> m_spare;
    uint64_t m_apart[2] = {}; // the pictures' fence after the last two lists of ExecuteApart
    bool m_isBehind = false;  // the display may have several waiting

    std::vector<PictureStep> m_picture;
    std::optional<Frame> m_frame;
    uint64_t m_signalled = 0;
    uint64_t m_held = 0;
    bool m_isInPicture = false; // between its begin and its frame
    bool m_isSpoiled = false;   // something it uses may be gone
    bool m_showsAgain = false;
    uint32_t m_turn = 0; // of the lists and their twins

    int64_t m_from = 0; // the time of the picture before
    int64_t m_to = 0;
    int64_t m_delay = 0; // how far what's shown is behind
    float m_lastLeft = 0.0f;
};

template <typename Device>
bool PictureQueue<Device>::Start(Device& device, std::function<void()> willShow)
{
    m_device = &device;
    m_willShow = std::move(willShow);
    m_event = platform::CreateAutoResetEvent();
    m_timer = platform::CreateWaitTimer();
    if (!m_event || !m_timer)
        return false;
    std::fill(std::begin(m_costs), std::end(m_costs), platform::QueryFrequency() / 500);
    m_thread = std::thread([this] { Work(); });
    return true;
}

template <typename Device>
void PictureQueue<Device>::Stop()
{
    if (m_thread.joinable())
    {
        m_ends = true;
        platform::SetEvent(m_event);
        m_thread.join();
    }
    if (m_event)
        platform::DestroyEvent(std::exchange(m_event, nullptr));
    if (m_timer)
        platform::DestroyWaitTimer(std::exchange(m_timer, nullptr));
}

template <typename Device>
void PictureQueue<Device>::Add(Step step)
{
    {
        const std::lock_guard lock(m_mutex);
        if (step.frame)
            m_wholeAt.push_back(platform::QueryCounter());
        m_steps.push_back(std::move(step));
    }
    platform::SetEvent(m_event);
}

template <typename Device>
void PictureQueue<Device>::Hurry(uint64_t value)
{
    uint64_t before = m_hurried.load();
    while (before < value && !m_hurried.compare_exchange_weak(before, value))
    {
    }
    platform::SetEvent(m_event);
}

template <typename Device>
void PictureQueue<Device>::Work()
{
    platform::SetCurrentThreadPriority(1);
    for (;;)
    {
        NoteFinished();
        if (m_held && m_hurried > m_signalled)
            Release();
        if (ShowKept(false))
            continue;
        if (std::optional<Step> step = Take())
            Give(*step);
        else if (m_ends)
            return;
        else if (!ShowAgain())
            WaitForWork(m_flights.empty() ? 0 : m_flights.front().number);
    }
}

template <typename Device>
void PictureQueue<Device>::WaitForWork(uint64_t number)
{
    if (number)
        m_device->SetEventAt(number, m_event);
    const int64_t next = m_kept.empty() ? m_nextAt : KeptAt();
    const int64_t left = std::max<int64_t>(next - platform::QueryCounter(), m_kept.empty() ? 0 : 1);
    platform::WaitEventOrTimer(m_event, m_timer, left);
}

template <typename Device>
bool PictureQueue<Device>::IsEarly() const
{
    return m_nextAt > platform::QueryCounter() && m_hurried <= m_signalled && !m_ends;
}

// While there's more to show, the next frame waits until it's whole and what's shown has got to where its picture is.
template <typename Device>
std::optional<QueueStep<Device>> PictureQueue<Device>::Take()
{
    const std::lock_guard lock(m_mutex);
    if (m_steps.empty())
        return std::nullopt;
    if (m_showsAgain && m_lastLeft > 0.0f && m_hurried <= m_signalled && !m_ends)
    {
        if (m_wholeAt.empty() || (m_wholeAt.size() == 1 && LeftAt(NextAt(kAgain)) > 0.0f))
            return std::nullopt;
    }
    const Step& first = m_steps.front();
    if (first.beginsPicture && IsEarly())
        return std::nullopt;
    if (!m_kept.empty() && !m_ends && (first.beginsPicture || (first.frame && !first.frame->showAt)))
        return std::nullopt; // the frames that were there before it come first
    std::optional<Step> step = std::move(m_steps.front());
    m_steps.pop_front();
    if (step->frame)
        m_wholeAt.pop_front();
    return step;
}

template <typename Device>
void PictureQueue<Device>::Give(Step& step)
{
    if (m_showsAgain)
        Release();
    if (step.beginsPicture)
        BeginPicture(step.time);
    const auto execute = [&](const std::vector<List>& lists)
    { m_kept.empty() ? m_device->Execute(lists, false) : ExecuteApart(lists); };
    if (!step.ahead.empty())
        execute(step.ahead);
    if (!step.lists.empty())
    {
        execute(step.lists);
        if (m_isInPicture)
            m_picture.push_back({{std::move(step.lists), std::move(step.twins)}});
    }
    if (step.value)
    {
        if (m_isInPicture)
            m_held = step.value;
        else
            Signal(step.value);
        if (m_held && m_hurried > m_signalled)
            Release();
    }
    if (step.dropsLater)
        DropKept();
    if (step.frame && step.frame->showAt && Keep(*step.frame))
        return;
    if (step.frame)
    {
        while (ShowKept(true))
        {
        }
        FreeSpare();
        m_frame = std::move(step.frame);
        m_showsAgain = std::exchange(m_isInPicture, false) && !m_isSpoiled;
        Show(*m_frame, m_showsAgain ? kFirst : kOther);
        m_turn = 1;
    }
}

template <typename Device>
bool PictureQueue<Device>::Keep(const Frame& frame)
{
    const uint64_t done = m_device->DonePicture();
    const auto spare = std::find_if(m_spare.begin(), m_spare.end(),
                                    [&](const std::unique_ptr<KeptFrame>& each) { return each->number <= done; });
    std::unique_ptr<KeptFrame> kept;
    if (spare != m_spare.end())
    {
        kept = std::move(*spare);
        m_spare.erase(spare);
    }
    else if (m_kept.size() + m_spare.size() < m_device->MostKept(frame))
    {
        kept = std::make_unique<KeptFrame>();
        kept->image = m_device->MakeKept(frame);
    }
    if (!kept || !kept->image)
        return false;
    kept->frame = m_device->Keep(*kept->image, frame);
    m_kept.push_back(std::move(kept));
    m_isInPicture = false;
    return true;
}

// The display shows them one after the other, so a little early they still last as long, and may take the GPU a while.
template <typename Device>
int64_t PictureQueue<Device>::KeptAt() const
{
    constexpr int64_t kEarlyMs = 12;
    return m_kept.front()->frame.showAt - platform::QueryFrequency() * kEarlyMs / 1000;
}

template <typename Device>
bool PictureQueue<Device>::ShowKept(bool isDue)
{
    while (!m_kept.empty() && m_kept.front()->frame.showAt > g_lastPictureAhead)
    {
        m_kept.front()->number = m_number + 1; // its image was drawn before the next picture
        m_spare.push_back(std::move(m_kept.front()));
        m_kept.pop_front();
    }
    if (m_kept.empty() || (!isDue && !m_ends && KeptAt() > platform::QueryCounter()))
        return false;
    std::unique_ptr<KeptFrame> kept = std::move(m_kept.front());
    m_kept.pop_front();
    Show(kept->frame, kOther);
    kept->number = m_number;
    m_spare.push_back(std::move(kept));
    return true;
}

template <typename Device>
void PictureQueue<Device>::DropKept()
{
    if (m_kept.empty() && m_spare.empty())
        return;
    m_device->SignalPicture(++m_number);
    m_device->WaitForPicture(m_number);
    m_kept.clear();
    m_spare.clear();
}

template <typename Device>
void PictureQueue<Device>::FreeSpare()
{
    if (m_spare.empty())
        return;
    const uint64_t done = m_device->DonePicture();
    std::erase_if(m_spare, [&](const std::unique_ptr<KeptFrame>& each) { return each->number <= done; });
}

template <typename Device>
void PictureQueue<Device>::Release()
{
    if (m_held)
        Signal(std::exchange(m_held, 0));
    m_isSpoiled = true;
    m_showsAgain = false;
}

// The GPU gets each list only once it's at the one before, so that a kept frame that's due never waits for them all.
template <typename Device>
void PictureQueue<Device>::ExecuteApart(const std::vector<List>& lists)
{
    for (const List list : lists)
    {
        while (!m_ends && m_device->DonePicture() < m_apart[0])
        {
            if (!ShowKept(false))
                WaitForWork(m_apart[0]);
        }
        m_device->Execute({list}, false);
        m_device->SignalPicture(++m_number);
        m_apart[0] = std::exchange(m_apart[1], m_number);
    }
}

template <typename Device>
void PictureQueue<Device>::Signal(uint64_t value)
{
    m_device->Signal(value);
    m_signalled = std::max(m_signalled, value);
}

template <typename Device>
void PictureQueue<Device>::SetLeft(const Frame* again, float left)
{
    m_device->BeginPicture(m_number + 1, again, left);
    m_lastLeft = left;
}

// The delay is what it takes for the next picture to be there when what's shown gets to this one. How long a frame has
// been held back doesn't count, or the delay could only grow, and the game would wait for it.
template <typename Device>
void PictureQueue<Device>::BeginPicture(int64_t time)
{
    m_picture.clear();
    m_isInPicture = true;
    m_isSpoiled = false;
    m_from = std::exchange(m_to, time);

    int64_t came = platform::QueryCounter();
    {
        const std::lock_guard lock(m_mutex);
        if (!m_wholeAt.empty())
            came = m_wholeAt.front();
    }
    const int64_t late = came + m_costs[kAgain] * static_cast<int64_t>(kPicturesAhead) + m_costs[kFirst] - m_from;
    const int64_t at = NextAt(kFirst);
    if (late > m_delay)
        m_delay = std::min(late, platform::QueryFrequency() / kLongestWaysPerSecond);
    else
        m_delay -= (m_delay - late) / kDelayTakenBack;
    SetLeft(nullptr, LeftAt(at));
}

template <typename Device>
bool PictureQueue<Device>::ShowAgain()
{
    if (!m_showsAgain || m_lastLeft <= 0.0f || m_flights.size() >= kPicturesAhead || IsEarly())
        return false;
    SetLeft(&*m_frame, std::min(LeftAt(NextAt(kAgain)), m_lastLeft));
    for (const PictureStep& step : m_picture)
        m_device->Execute(step.lists[m_turn], true);
    m_turn ^= 1;
    Show(*m_frame, kAgain);
    return true;
}

template <typename Device>
void PictureQueue<Device>::Show(const Frame& frame, Kind kind)
{
    m_device->CopyToWindow(m_number + 1, frame);
    m_expected = NextAt(kind);
    const int64_t now = platform::QueryCounter();
    m_device->SignalPicture(++m_number);
    m_flights.push_back({m_number, kind, now});
    // One that's a little late doesn't move those after it. The game itself holds back those that wait for the
    // display and only come with an update.
    const uint32_t most = frame.syncInterval && !m_showsAgain ? 0 : g_mostPicturesPerSecond.load();
    const int64_t apart = most ? platform::QueryFrequency() / most : 0;
    m_nextAt = most ? std::clamp(m_nextAt, now - apart, now) + apart : 0;
    // Without an interval it takes the place of those the display still has. They'd never get fewer on their own, as there's
    // one for each that's shown, and all would be later by them.
    const bool replaces = frame.showAt ? platform::QueryCounter() > frame.showAt : std::exchange(m_isBehind, false);
    m_willShow();
    const bool hasWaited = m_device->Present(frame, replaces ? 0 : frame.syncInterval);
    m_isBehind |= frame.showAt || (frame.syncInterval && !m_showsAgain && hasWaited);
    platform::ShowGameWindow();
    m_shownCount.fetch_add(1, std::memory_order_relaxed);
    // Else pictures would pile up for the display, each of them later than it had to be.
    if (frame.syncInterval && m_showsAgain && m_hurried <= m_signalled && !m_ends)
        platform::WaitForVerticalBlank();
}

// Only what finishes on its own says how long it took.
template <typename Device>
void PictureQueue<Device>::NoteFinished()
{
    const uint64_t done = m_device->DonePicture();
    m_device->NoteDone(done);
    if (m_flights.empty() || m_flights.front().number > done)
        return;
    const int64_t now = platform::QueryCounter();
    const Flight first = m_flights.front();
    m_flights.pop_front();
    if (m_flights.empty() || m_flights.front().number > done)
    {
        const int64_t took = now - std::max(first.begun, m_finishedAt);
        m_costs[first.kind] += (took - m_costs[first.kind]) / kCostTaken;
    }
    while (!m_flights.empty() && m_flights.front().number <= done)
        m_flights.pop_front();
    m_finishedAt = now;
    m_expected = now;
    for (const Flight& flight : m_flights)
        m_expected += m_costs[flight.kind];
}

template <typename Device>
int64_t PictureQueue<Device>::NextAt(Kind kind) const
{
    return std::max({platform::QueryCounter(), m_expected, m_nextAt}) + m_costs[kind];
}

template <typename Device>
float PictureQueue<Device>::LeftAt(int64_t at) const
{
    const int64_t way = m_to - m_from;
    if (way <= 0 || way > platform::QueryFrequency() / kLongestWaysPerSecond)
        return 0.0f;
    const int64_t gone = at - m_delay - m_from;
    return 1.0f - std::clamp(static_cast<float>(gone) / static_cast<float>(way), 0.0f, 1.0f);
}
} // namespace render
