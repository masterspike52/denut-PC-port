#include "render/heap_pool_d3d12.h"

#include <iterator>
#include <utility>

namespace render
{
namespace
{
constexpr uint64_t kHeapSize = 64ull << 20;
constexpr uint64_t kGreatestSize = kHeapSize / 4; // anything bigger gets memory of its own
constexpr uint64_t kSpareBelow = kHeapSize / 2;   // of free space in the newest heap, for the next to be made
} // namespace

struct HeapBlock
{
    Microsoft::WRL::ComPtr<ID3D12Heap> heap;
    std::map<uint64_t, uint64_t> free; // sizes by offset; neighbours are always one
    uint64_t room = kHeapSize;
};

HeapPool::HeapPool() = default;

HeapPool::~HeapPool()
{
    if (m_spare.valid())
        m_spare.wait();
}

void HeapPool::Init(ID3D12Device* device, D3D12_HEAP_FLAGS flags)
{
    m_device = device;
    m_flags = flags;
    MakeSpare();
}

void HeapPool::MakeSpare()
{
    m_spare = std::async(std::launch::async,
                         [device = m_device, flags = m_flags]
                         {
                             D3D12_HEAP_DESC desc = {};
                             desc.SizeInBytes = kHeapSize;
                             desc.Properties.Type = D3D12_HEAP_TYPE_DEFAULT;
                             desc.Alignment = D3D12_DEFAULT_RESOURCE_PLACEMENT_ALIGNMENT;
                             // Whatever goes there is written whole, but older versions of Windows insist on zeros.
                             desc.Flags = flags | D3D12_HEAP_FLAG_CREATE_NOT_ZEROED;
                             HeapPointer heap;
                             if (SUCCEEDED(device->CreateHeap(&desc, IID_PPV_ARGS(&heap))))
                                 return heap;
                             desc.Flags = flags;
                             device->CreateHeap(&desc, IID_PPV_ARGS(&heap));
                             return heap;
                         });
}

HeapPlace HeapPool::AllocateIn(HeapBlock& block, uint64_t size, uint64_t alignment)
{
    if (block.room < size)
        return {};
    for (auto it = block.free.begin(); it != block.free.end(); ++it)
    {
        const auto [start, length] = *it;
        const uint64_t offset = (start + alignment - 1) / alignment * alignment;
        if (offset + size > start + length)
            continue;
        block.free.erase(it);
        if (offset > start)
            block.free[start] = offset - start;
        if (offset + size < start + length)
            block.free[offset + size] = start + length - offset - size;
        block.room -= size;
        return {&block, offset, size};
    }
    return {};
}

HeapPlace HeapPool::Allocate(uint64_t size, uint64_t alignment)
{
    if (!m_device || !size || size > kGreatestSize)
        return {};
    HeapPlace place;
    for (const std::unique_ptr<HeapBlock>& block : m_blocks)
    {
        place = AllocateIn(*block, size, alignment);
        if (place.block)
            break;
    }
    if (!place.block)
    {
        if (!m_spare.valid())
            MakeSpare();
        HeapPointer heap = m_spare.get();
        if (!heap)
            return {};
        auto block = std::make_unique<HeapBlock>();
        block->heap = std::move(heap);
        block->free[0] = kHeapSize;
        m_blocks.push_back(std::move(block));
        place = AllocateIn(*m_blocks.back(), size, alignment);
    }
    if (m_blocks.back()->room < kSpareBelow && !m_spare.valid())
        MakeSpare();
    return place;
}

void HeapPool::Free(const HeapPlace& place)
{
    if (!place.block)
        return;
    std::map<uint64_t, uint64_t>& free = place.block->free;
    auto added = free.emplace(place.offset, place.size).first;
    place.block->room += place.size;
    if (const auto next = std::next(added); next != free.end() && added->first + added->second == next->first)
    {
        added->second += next->second;
        free.erase(next);
    }
    if (added != free.begin())
    {
        const auto before = std::prev(added);
        if (before->first + before->second == added->first)
        {
            before->second += added->second;
            free.erase(added);
        }
    }
}

ID3D12Heap* HeapPool::HeapOf(const HeapPlace& place)
{
    return place.block->heap.Get();
}
} // namespace render
