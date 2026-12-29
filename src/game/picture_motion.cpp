#include "game/picture_motion.h"

#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstring>
#include <iterator>
#include <type_traits>
#include <utility>

#include "core/frame_timer.h"
#include "game/ray_tracing.h"
#include "game/render_frame.h"
#include "game/worlds.h"
#include "libraries/d3d.h"
#include "platform/platform.h"
#include "platform/window.h"
#include "render/picture_rate.h"
#include "render/renderer.h"
#include "render/work_clock.h"

namespace
{
constexpr uint32_t kMostUpdatesPerSecond = 120;
constexpr float kLongestStep = 0.1f;  // in seconds; what's seen isn't moved over a longer one
constexpr float kFastest = 200.0f;    // in metres per second; faster is a jump
constexpr float kJump = 1.0f;         // in metres, on top of that
constexpr float kLeastFacing = 0.94f; // the cosine of a turn that isn't a cut to another camera
constexpr double kLeastTrace = 2.4;   // of a turn's matrix, at about 45 degrees; along a wider one things would shrink
constexpr double kMostTrace = 3.6;    // when it also grew

constexpr Matrix44 kIdentity{{{1.0f, 0.0f, 0.0f, 0.0f}, {0.0f, 1.0f, 0.0f, 0.0f}, {0.0f, 0.0f, 1.0f, 0.0f},
                              {0.0f, 0.0f, 0.0f, 1.0f}}};

std::atomic<uint32_t> s_refreshRate{0}; // of the display, while pictures wait for it

// The display's rate only changes with its settings or when the window goes to another, so it's asked now and then.
void NoteRefreshRate()
{
    static int64_t askNext = 0;
    const int64_t now = platform::QueryCounter();
    if (now < askNext)
        return;
    askNext = now + platform::QueryFrequency();
    s_refreshRate = platform::DisplayRefreshRate();
}

// Whether more pictures may be shown than there are updates.
bool LeavesPicturesBetween()
{
    const uint32_t cap = render::g_mostPicturesPerSecond;
    return (!cap || cap > kMostUpdatesPerSecond) &&
           (!render::g_waitsForVerticalBlank || s_refreshRate > kMostUpdatesPerSecond);
}

// How many of the display's blanks go by with each update, or 0 when the cap isn't near a whole part of its rate.
uint32_t BlanksPerUpdate(uint32_t refreshRate, uint32_t cap)
{
    constexpr double kMostOff = 0.05;
    if (!cap || cap >= refreshRate)
        return 1;
    const double blanks = static_cast<double>(refreshRate) / cap;
    const double nearest = std::round(blanks);
    return std::abs(blanks - nearest) <= nearest * kMostOff ? static_cast<uint32_t>(nearest) : 0;
}

PictureMatrix InDoubles(const Matrix44& matrix)
{
    PictureMatrix out;
    for (int i = 0; i < 4; ++i)
    {
        const Vec4& row = matrix.r[i];
        out.m[i][0] = row.x;
        out.m[i][1] = row.y;
        out.m[i][2] = row.z;
        out.m[i][3] = row.w;
    }
    return out;
}

Matrix44 InFloats(const PictureMatrix& matrix)
{
    Matrix44 out;
    for (int i = 0; i < 4; ++i)
    {
        const double(&row)[4] = matrix.m[i];
        out.r[i] = Vec4{static_cast<float>(row[0]), static_cast<float>(row[1]), static_cast<float>(row[2]),
                        static_cast<float>(row[3])};
    }
    return out;
}

PictureMatrix Multiply(const PictureMatrix& a, const PictureMatrix& b)
{
    PictureMatrix out;
    for (int i = 0; i < 4; ++i)
    {
        for (int j = 0; j < 4; ++j)
            out.m[i][j] = a.m[i][0] * b.m[0][j] + a.m[i][1] * b.m[1][j] + a.m[i][2] * b.m[2][j] + a.m[i][3] * b.m[3][j];
    }
    return out;
}

// By elimination. False for a matrix without an inverse.
bool Invert(PictureMatrix from, PictureMatrix* out)
{
    *out = InDoubles(kIdentity);
    for (int column = 0; column < 4; ++column)
    {
        int pivot = column;
        for (int row = column + 1; row < 4; ++row)
        {
            if (std::fabs(from.m[row][column]) > std::fabs(from.m[pivot][column]))
                pivot = row;
        }
        const double value = from.m[pivot][column];
        if (!(std::fabs(value) > 1e-12))
            return false;
        std::swap(from.m[pivot], from.m[column]);
        std::swap(out->m[pivot], out->m[column]);
        for (int i = 0; i < 4; ++i)
        {
            from.m[column][i] /= value;
            out->m[column][i] /= value;
        }
        for (int row = 0; row < 4; ++row)
        {
            if (row == column)
                continue;
            const double share = from.m[row][column];
            for (int i = 0; i < 4; ++i)
            {
                from.m[row][i] -= share * from.m[column][i];
                out->m[row][i] -= share * out->m[column][i];
            }
        }
    }
    return true;
}

// What a place in clip space changes by, given where it goes.
Matrix44 ChangeOf(PictureMatrix whole)
{
    for (int i = 0; i < 4; ++i)
        whole.m[i][i] -= 1.0;
    return InFloats(whole);
}

Matrix44 ChangeOf(const PictureView& view, const Matrix44& toWorldThen)
{
    return ChangeOf(Multiply(Multiply(view.toWorld, InDoubles(toWorldThen)), view.toScreenThen));
}

float LengthSquared(float x, float y, float z)
{
    return x * x + y * y + z * z;
}

// How far something may have gone without having jumped, squared.
float MostWaySquared(float seconds)
{
    const float way = kJump + kFastest * seconds;
    return way * way;
}

// Whether what moves by it at the place could have got there on its own.
bool IsSteady(const PictureMatrix& motion, const Vec4& place, float mostWaySquared)
{
    const double trace = motion.m[0][0] + motion.m[1][1] + motion.m[2][2];
    if (!(trace > kLeastTrace && trace < kMostTrace))
        return false;
    double moved[3];
    for (int i = 0; i < 3; ++i)
        moved[i] = place.x * motion.m[0][i] + place.y * motion.m[1][i] + place.z * motion.m[2][i] + motion.m[3][i];
    return LengthSquared(static_cast<float>(moved[0] - place.x), static_cast<float>(moved[1] - place.y),
                         static_cast<float>(moved[2] - place.z)) < mostWaySquared;
}

const PictureView& ViewOf(const PictureMotion& motion, int32_t viewport, PictureProjection projection)
{
    return motion.views[viewport][static_cast<size_t>(projection)];
}
} // namespace

EntryMotions::Slot& EntryMotions::SlotOf(const ModelInstance* model)
{
    size_t at = (reinterpret_cast<uintptr_t>(model) >> 4) * 0x9E3779B97F4A7C15ull >> 50;
    while (m_slots[at].model && m_slots[at].model != model)
        at = (at + 1) % kSlots;
    return m_slots[at];
}

const EntryMotions::Slot* EntryMotions::FindSlot(const ModelInstance* model) const
{
    if (m_slots.empty())
        return nullptr;
    const Slot& slot = const_cast<EntryMotions*>(this)->SlotOf(model);
    return slot.model ? &slot : nullptr;
}

// An entry is the one of the frame before with the same model, and of several, the one with the same place among them.
void EntryMotions::WorkOut(const WorldDrawList& list, const EntryMotions* then, float seconds)
{
    static_assert(kSlots == size_t{1} << (64 - 50));
    static_assert(kSlots >= 2 * std::extent_v<decltype(WorldDrawList::entries)>);
    const auto count = static_cast<size_t>(list.entryCount);
    m_slots.assign(kSlots, Slot{});
    m_moved.assign(count, -1);
    m_placed.clear();
    m_motions.clear();
    for (size_t i = 0; i < count; ++i)
    {
        const WorldDrawEntry& entry = list.entries[i];
        if (!entry.model || entry.boxIndex != -1) // a level's box never moves
            continue;
        const auto placed = static_cast<int32_t>(m_placed.size());
        m_placed.push_back({entry.model, static_cast<int32_t>(i), -1, *entry.matrix});
        Slot& slot = SlotOf(entry.model);
        if (slot.model)
            m_placed[static_cast<size_t>(slot.last)].next = placed;
        else
            slot = {entry.model, placed, placed, 0};
        slot.last = placed;
        ++slot.count;
    }
    if (!then)
        return;

    const float mostWaySquared = MostWaySquared(seconds);
    for (size_t i = 0; i < m_placed.size(); ++i)
    {
        const Slot& slot = SlotOf(m_placed[i].model);
        if (slot.first != static_cast<int32_t>(i))
            continue;
        const Slot* const before = then->FindSlot(slot.model);
        if (!before || before->count != slot.count)
            continue;
        int32_t from = before->first;
        for (int32_t to = slot.first; to >= 0; to = m_placed[static_cast<size_t>(to)].next)
        {
            const Placed& now = m_placed[static_cast<size_t>(to)];
            const Placed& was = then->m_placed[static_cast<size_t>(from)];
            from = was.next;
            if (!std::memcmp(&now.matrix, &was.matrix, sizeof(now.matrix)))
                continue;
            PictureMatrix back;
            if (!Invert(InDoubles(now.matrix), &back))
                continue;
            back = Multiply(back, InDoubles(was.matrix));
            if (!IsSteady(back, list.entries[now.entry].center, mostWaySquared))
                continue;
            m_moved[static_cast<size_t>(now.entry)] = static_cast<int32_t>(m_motions.size());
            m_motions.push_back(InFloats(back));
        }
    }
}

bool PicturesBetween_AreShown()
{
    static const bool isWanted = !platform::HasArgument("-onepicture") && !platform::HasArgument("-30fps");
    const bool tracesRays = RayTracing_Effects() != 0; // once for each frame is enough
    return isWanted && !tracesRays && LeavesPicturesBetween() && render::ShowsPicturesBetween();
}

void PictureMotion_NoteViews(WorldRenderer* renderer)
{
    const RendererFrameBuffer& buffer = *renderer->buffers[renderer->filledBuffer];
    PictureMotion& motion = *buffer.motion;
    const PictureMotion* const then =
        renderer->drawnBuffer >= 0 ? renderer->buffers[renderer->drawnBuffer]->motion : nullptr;
    motion.time = g_bootTimestamp + g_lastElapsedCounter;
    motion.seconds = then ? static_cast<float>(static_cast<double>(motion.time - then->time) /
                                               static_cast<double>(platform::QueryFrequency()))
                          : 0.0f;
    const bool isNext = then && PicturesBetween_AreShown() && motion.seconds > 0.0f && motion.seconds < kLongestStep;
    motion.then = isNext ? then : nullptr;

    for (size_t viewport = 0; viewport < std::size(motion.views); ++viewport)
    {
        const RendererViewFrame& frame = buffer.views[viewport];
        motion.isStarted[viewport] = frame.isStarted != 0;
        motion.hasMoved[viewport] = false;
        if (!frame.isStarted)
            continue;
        const Matrix44* const projections[kPictureProjections] = {&frame.firstBiasedProjection,
                                                                  &frame.secondBiasedProjection, &frame.projection};
        for (size_t i = 0; i < kPictureProjections; ++i)
            motion.viewProjections[viewport][i] = Matrix44_Multiply(frame.view, *projections[i]);
        const Vec4& eye = motion.eyes[viewport] = frame.eye;
        const Vec4& forward = motion.forwards[viewport] =
            Vec4{frame.view.r[0].z, frame.view.r[1].z, frame.view.r[2].z, 0.0f};
        if (!isNext || !then->isStarted[viewport])
            continue;

        const Vec4& eyeThen = then->eyes[viewport];
        const Vec4& forwardThen = then->forwards[viewport];
        if (forward.x * forwardThen.x + forward.y * forwardThen.y + forward.z * forwardThen.z < kLeastFacing ||
            LengthSquared(eye.x - eyeThen.x, eye.y - eyeThen.y, eye.z - eyeThen.z) > MostWaySquared(motion.seconds))
            continue;
        bool hasInverses = true;
        for (size_t i = 0; i < kPictureProjections; ++i)
        {
            PictureView& view = motion.views[viewport][i];
            hasInverses &= Invert(InDoubles(motion.viewProjections[viewport][i]), &view.toWorld);
            view.toScreenThen = InDoubles(then->viewProjections[viewport][i]);
            view.motion = ChangeOf(Multiply(view.toWorld, view.toScreenThen));
        }
        motion.eyesThen[viewport] = eyeThen;
        motion.hasMoved[viewport] = hasInverses;
    }
}

void PictureMotion_NoteEntries(const RendererFrameBuffer* buffer, const WorldDrawList* list, int32_t viewport)
{
    PictureMotion& motion = *buffer->motion;
    if (!motion.then && !PicturesBetween_AreShown())
        return;
    motion.entries[viewport].WorkOut(
        *list, motion.hasMoved[viewport] ? &motion.then->entries[viewport] : nullptr, motion.seconds);
}

void PictureMotion_SetView(D3DDevice* device, const RendererFrameBuffer* buffer, int32_t viewport,
                           PictureProjection projection)
{
    const PictureMotion& motion = *buffer->motion;
    D3DDevice_SetMotion(device, motion.hasMoved[viewport] ? &ViewOf(motion, viewport, projection).motion : nullptr);
}

void PictureMotion_SetAtEye(D3DDevice* device, const RendererFrameBuffer* buffer, int32_t viewport)
{
    const PictureMotion& motion = *buffer->motion;
    if (!motion.hasMoved[viewport])
    {
        D3DDevice_SetMotion(device, nullptr);
        return;
    }
    const Vec4& eye = motion.eyes[viewport];
    const Vec4& eyeThen = motion.eyesThen[viewport];
    Matrix44 back = kIdentity;
    back.r[3] = Vec4{eyeThen.x - eye.x, eyeThen.y - eye.y, eyeThen.z - eye.z, 1.0f};
    const Matrix44 change = ChangeOf(ViewOf(motion, viewport, PictureProjection::Whole), back);
    D3DDevice_SetMotion(device, &change);
}

EntryMotionSetter::EntryMotionSetter(D3DDevice* device, const RendererFrameBuffer* buffer, const WorldDrawList* list,
                                     int32_t viewport, PictureProjection projection)
    : m_device(device), m_buffer(buffer), m_list(list), m_viewport(viewport), m_projection(projection)
{
    PictureMotion_SetView(device, buffer, viewport, projection);
}

void EntryMotionSetter::Set(const WorldDrawEntry* entry)
{
    const PictureMotion& motion = *m_buffer->motion;
    if (!motion.hasMoved[m_viewport])
        return;
    const Matrix44* const back =
        motion.entries[m_viewport].Find(static_cast<int32_t>(entry - m_list->entries));
    if (back)
    {
        const Matrix44 change = ChangeOf(ViewOf(motion, m_viewport, m_projection), *back);
        D3DDevice_SetMotion(m_device, &change);
    }
    else if (!m_isViews)
        PictureMotion_SetView(m_device, m_buffer, m_viewport, m_projection);
    m_isViews = !back;
}

bool PictureMotion_BeginPicture(D3DDevice* device, const WorldRenderer* renderer)
{
    if (renderer->drawnBuffer < 0)
        return false;
    // A frame that began with pictures in mind keeps them, though the frame cap may have changed since.
    const PictureMotion& motion = *renderer->buffers[renderer->drawnBuffer]->motion;
    if ((!motion.then && !PicturesBetween_AreShown()) || (!motion.isStarted[0] && !motion.isStarted[1]))
        return false;
    D3DDevice_BeginPicture(device, motion.time);
    return true;
}

void PictureMotion_WaitForNextUpdate(bool hasPictures)
{
    static int64_t next = 0;
    const render::Waiting waiting;
    const uint32_t cap = render::g_mostPicturesPerSecond;
    const bool isSynced = render::g_waitsForVerticalBlank;
    if (isSynced)
        NoteRefreshRate();
    uint32_t rate = cap;
    if (hasPictures && LeavesPicturesBetween())
    {
        rate = kMostUpdatesPerSecond;
    }
    else if (isSynced)
    {
        const uint32_t refreshRate = s_refreshRate;
        const uint32_t blanks = BlanksPerUpdate(refreshRate, cap);
        // To half a blank before it, as they don't come at the very rate.
        const int64_t until = next + platform::QueryFrequency() * (2 * int64_t{blanks} - 1) / (2 * int64_t{refreshRate});
        bool hasWaited = blanks && platform::WaitForVerticalBlank();
        while (hasWaited && platform::QueryCounter() < until)
            hasWaited = platform::WaitForVerticalBlank();
        if (hasWaited)
        {
            next = platform::QueryCounter();
            return;
        }
        rate = cap ? std::min(cap, refreshRate) : refreshRate;
    }
    if (!rate)
        return;
    const int64_t now = platform::QueryCounter();
    next = std::max(now, next + platform::QueryFrequency() / rate);
    platform::WaitUntilCounter(next);
}
