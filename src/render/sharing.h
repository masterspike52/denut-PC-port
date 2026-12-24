#pragma once

#include <atomic>
#include <cstdint>
#include <mutex>
#include <utility>

// How several threads use the renderer's caches at once to put draws together: they look things up freely, and make
// what's missing one at a time.
namespace render
{
struct Sharing
{
    std::mutex mutex;  // held to make something, which goes to the backend ahead of the draws being put together
    // These change only while a single thread is at it.
    bool isOn = false;
    uint64_t run = 0; // counts the times it was on
};

// Several threads can note the same frame at once.
inline void Touch(uint64_t& lastFrame, uint64_t frame)
{
    const std::atomic_ref<uint64_t> last(lastFrame);
    if (last.load(std::memory_order_relaxed) != frame)
        last.store(frame, std::memory_order_relaxed);
}

// A std::map, std::unordered_map or FlatMap whose contents don't move while it's shared: what's added then is kept apart.
template <typename Map>
class SharedMap
{
public:
    using Key = typename Map::key_type;
    using Value = typename Map::mapped_type;

    explicit SharedMap(const Sharing& sharing) : m_sharing(sharing) {}

    // Null for what isn't there, or was only added since the sharing began.
    Value* Find(const Key& key)
    {
        const auto found = m_all.find(key);
        return found == m_all.end() ? nullptr : &found->second;
    }

    // These two with the mutex held.
    Value* FindAdded(const Key& key)
    {
        const auto found = m_added.find(key);
        return found == m_added.end() ? Find(key) : &found->second;
    }
    Value& Add(const Key& key, Value value)
    {
        return (m_sharing.isOn ? m_added : m_all).insert_or_assign(key, std::move(value)).first->second;
    }

    // These two only while it isn't shared.
    Map& All() { return m_all; }
    void EndSharing()
    {
        if (!m_added.empty())
            m_all.merge(m_added);
    }

private:
    const Sharing& m_sharing;
    Map m_all;
    Map m_added;
};
} // namespace render
