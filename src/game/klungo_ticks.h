#pragma once

#include <cmath>
#include <cstdint>

#include "core/frame_timer.h"

// Port-only: Klungo's games count frames, so they run 30 ticks a second whatever the frame rate is. What moves is
// drawn on its way from where it was a tick ago to where it is.
class KlungoTicks
{
public:
    // How many ticks a frame of that many seconds has to run.
    int32_t Advance(float frameTime)
    {
        m_ahead += frameTime;
        const auto due = static_cast<int32_t>(m_ahead * kXboxFrameRate);
        m_ahead = std::fmax(m_ahead - static_cast<float>(due) * kXboxFrameTime, 0.0f);
        return due;
    }
    // How much of the way from the tick before to the last one the picture shows, 0 to 1.
    float Share() const { return std::fmin(m_ahead * kXboxFrameRate, 1.0f); }

private:
    float m_ahead = 0.0f; // the time since the last tick
};

inline float Klungo_Between(float before, float now, float share)
{
    return before + (now - before) * share;
}

// Where a sprite was before the last tick. A sprite that's new or was put somewhere else has none.
struct KlungoPlace
{
    bool isKnown = false;
    float x = 0.0f;
    float y = 0.0f;
    float scaleX = 1.0f;
    float scaleY = 1.0f;
    float rotationAngle = 0.0f;
};

template <typename Sprite>
KlungoPlace KlungoPlace_Of(const Sprite& sprite)
{
    return {true, sprite.x, sprite.y, sprite.scaleX, sprite.scaleY, sprite.rotationAngle};
}

// Where it shows between the two. A flip isn't gone through, and a turn takes the shorter way.
template <typename Sprite>
KlungoPlace KlungoPlace_Shown(const Sprite& sprite, float share)
{
    constexpr float kTurn = 6.2831855f;
    const KlungoPlace now = KlungoPlace_Of(sprite);
    const KlungoPlace& before = sprite.before;
    if (!before.isKnown)
        return now;
    const auto scale = [share](float from, float to) { return from * to < 0.0f ? to : Klungo_Between(from, to, share); };
    const float turned = std::remainder(now.rotationAngle - before.rotationAngle, kTurn);
    return {true,
            Klungo_Between(before.x, now.x, share),
            Klungo_Between(before.y, now.y, share),
            scale(before.scaleX, now.scaleX),
            scale(before.scaleY, now.scaleY),
            now.rotationAngle - turned * (1.0f - share)};
}

template <typename Sprite>
void KlungoPlace_Put(Sprite* sprite, const KlungoPlace& place)
{
    sprite->x = place.x;
    sprite->y = place.y;
    sprite->scaleX = place.scaleX;
    sprite->scaleY = place.scaleY;
    sprite->rotationAngle = place.rotationAngle;
    sprite->transformChanged = 1;
}

// Has a sprite where it shows for as long as this lives, for drawing it.
template <typename Sprite>
class KlungoShownSprite
{
public:
    KlungoShownSprite(Sprite* sprite, float share) : m_sprite(sprite), m_now(KlungoPlace_Of(*sprite))
    {
        KlungoPlace_Put(sprite, KlungoPlace_Shown(*sprite, share));
    }
    ~KlungoShownSprite() { KlungoPlace_Put(m_sprite, m_now); }
    KlungoShownSprite(const KlungoShownSprite&) = delete;
    KlungoShownSprite& operator=(const KlungoShownSprite&) = delete;

private:
    Sprite* m_sprite;
    KlungoPlace m_now;
};
