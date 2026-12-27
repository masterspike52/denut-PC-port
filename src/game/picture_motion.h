#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <vector>

#include "core/math.h"

struct D3DDevice;
struct ModelInstance;
struct RendererFrameBuffer;
struct WorldDrawEntry;
struct WorldDrawList;
struct WorldRenderer;

// Port-only: how far the views and objects of a frame moved since the one before it. With that the graphics card shows
// pictures in between, without the game's own update having to run for each.

// Which of a view's projections a pass draws with.
enum class PictureProjection : uint8_t
{
    FirstBiased,
    SecondBiased,
    Whole,
};
constexpr size_t kPictureProjections = 3;

// In doubles, as it goes to clip space and back.
struct PictureMatrix
{
    double m[4][4];
};

// One view's, with one projection.
struct PictureView
{
    PictureMatrix toWorld;      // from clip space now
    PictureMatrix toScreenThen; // from the world to clip space a frame ago
    Matrix44 motion;            // what D3DDevice_SetMotion takes, for what stands still
};

// The movement of a draw list's entries, worked out on the first worker after the list is whole.
class EntryMotions
{
public:
    // then is the frame before's, or null; seconds is how long ago that was.
    void WorkOut(const WorldDrawList& list, const EntryMotions* then, float seconds);
    // From the world now to the world a frame ago; null for an entry that stands still.
    const Matrix44* Find(int32_t entry) const
    {
        const int32_t moved = m_moved[static_cast<size_t>(entry)];
        return moved < 0 ? nullptr : &m_motions[static_cast<size_t>(moved)];
    }

private:
    static constexpr size_t kSlots = 0x4000; // twice what a list holds

    struct Placed
    {
        const ModelInstance* model;
        int32_t entry;
        int32_t next; // the next placed one of the same model, or -1
        Matrix44 matrix;
    };
    struct Slot
    {
        const ModelInstance* model;
        int32_t first;
        int32_t last;
        int32_t count;
    };

    Slot& SlotOf(const ModelInstance* model);
    const Slot* FindSlot(const ModelInstance* model) const;

    std::vector<Placed> m_placed;
    std::vector<Slot> m_slots;
    std::vector<int32_t> m_moved; // by entry, an index into motions or -1
    std::vector<Matrix44> m_motions;
};

// One of a renderer's two buffers' motions.
struct PictureMotion
{
    int64_t time = 0;                    // the update's, as platform::QueryCounter gives it
    float seconds = 0.0f;                // since the frame before's
    const PictureMotion* then = nullptr; // the other buffer's, when that has the frame before
    bool isStarted[2] = {};              // per viewport: it has a view
    bool hasMoved[2] = {};               // and it moved there from the frame before's, instead of being somewhere else
    Matrix44 viewProjections[2][kPictureProjections];
    Vec4 eyes[2];
    Vec4 eyesThen[2]; // set with hasMoved
    Vec4 forwards[2];
    std::array<PictureView, kPictureProjections> views[2];
    EntryMotions entries[2];
};

// -onepicture turns it off, and so does what can't do it, or a frame cap or display that updates alone can keep up with.
bool PicturesBetween_AreShown();

// After the buffer that's being filled got its views.
void PictureMotion_NoteViews(WorldRenderer* renderer);
// After the viewport's draw items are all there.
void PictureMotion_NoteEntries(const RendererFrameBuffer* buffer, const WorldDrawList* list, int32_t viewport);

// The next draws are of things that stand still in the viewport's world.
void PictureMotion_SetView(D3DDevice* device, const RendererFrameBuffer* buffer, int32_t viewport,
                           PictureProjection projection = PictureProjection::Whole);
// And these of something that goes wherever the eye goes.
void PictureMotion_SetAtEye(D3DDevice* device, const RendererFrameBuffer* buffer, int32_t viewport);

// Sets each entry's motion ahead of its draws. Begins with the view's.
class EntryMotionSetter
{
public:
    EntryMotionSetter(D3DDevice* device, const RendererFrameBuffer* buffer, const WorldDrawList* list, int32_t viewport,
                      PictureProjection projection = PictureProjection::Whole);
    void Set(const WorldDrawEntry* entry);
    bool IsStill() const { return m_isViews; } // the last entry only moved with the view

private:
    D3DDevice* m_device;
    const RendererFrameBuffer* m_buffer;
    const WorldDrawList* m_list;
    int32_t m_viewport;
    PictureProjection m_projection;
    bool m_isViews = true; // what's set is the view's
};

// The main view's draws begin. False when the frame has no view, so there's just the one picture of it.
bool PictureMotion_BeginPicture(D3DDevice* device, const WorldRenderer* renderer);
// Keeps updates from coming faster than they're needed, which leaves the graphics card its time for pictures, and from
// going over the frame cap. With vsync they come with the display's blanks, unless it's faster than they are.
void PictureMotion_WaitForNextUpdate(bool hasPictures);
