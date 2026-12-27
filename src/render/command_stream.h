#pragma once

#include <algorithm>
#include <cstddef>
#include <cstring>
#include <memory>
#include <new>
#include <type_traits>
#include <utility>

namespace render
{
// Commands for the graphics card, noted down to be recorded on another thread. Recording is what the backend's take.
template <typename Recording>
class CommandStream
{
public:
    // Notes down a function to call with the Recording and with extra bytes, which the caller fills in where the result
    // says, before the next call.
    template <typename Command>
    std::byte* Add(const Command& command, size_t extra = 0)
    {
        static_assert(std::is_trivially_copyable_v<Command> && alignof(Command) <= kAlignment);
        constexpr size_t kCommand = AlignUp(sizeof(Header));
        constexpr size_t kExtra = kCommand + AlignUp(sizeof(Command));
        const size_t size = kExtra + AlignUp(extra);
        if (m_size - m_used < size)
            Grow(size);
        std::byte* const start = m_memory.get() + m_used;
        m_used += size;
        const auto play = [](Recording recording, std::byte* at)
        { (*std::launder(reinterpret_cast<const Command*>(at + kCommand)))(recording, at + kExtra); };
        new (start) Header{play, size};
        new (start + kCommand) Command(command);
        return start + kExtra;
    }

    bool IsEmpty() const { return !m_used; }
    void Clear() { m_used = 0; } // but keeps the memory

    void Play(Recording recording) const
    {
        for (size_t at = 0; at < m_used;)
        {
            std::byte* const start = m_memory.get() + at;
            const Header header = *std::launder(reinterpret_cast<const Header*>(start));
            header.play(recording, start);
            at += header.size;
        }
    }

private:
    static constexpr size_t kAlignment = 16;
    static constexpr size_t kLeastBytes = 64 << 10;

    struct Header
    {
        void (*play)(Recording recording, std::byte* start);
        size_t size; // up to the next one
    };

    static constexpr size_t AlignUp(size_t size) { return (size + kAlignment - 1) & ~(kAlignment - 1); }

    void Grow(size_t size)
    {
        const size_t grown = std::max({kLeastBytes, 2 * m_size, m_used + size});
        auto memory = std::make_unique_for_overwrite<std::byte[]>(grown);
        if (m_used)
            std::memcpy(memory.get(), m_memory.get(), m_used);
        m_memory = std::move(memory);
        m_size = grown;
    }

    std::unique_ptr<std::byte[]> m_memory;
    size_t m_size = 0;
    size_t m_used = 0;
};
} // namespace render
